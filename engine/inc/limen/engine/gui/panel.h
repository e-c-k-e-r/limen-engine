#pragma once

#include <limen/config.h>
#include <limen/engine/gui/gui.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/ext/json/json.h>
#include <functional>

namespace limen {
	namespace gui {
		// how panels look: colours, fonts, corners and edges; data/skins/<name>.json, over another's (`base`) or these
		struct LIMEN_API Skin {
			limen::stl::string name = "default";
			// flat: what is lit has an accent's edge (the test card's, the console's); bevel: controls are raised and sunken by a light and a shaded edge
			bool bevel = false;
			pod::Vector4f ground = { 0.05f, 0.06f, 0.09f, 0.85f }; // a panel's, a window's
			pod::Vector4f title = { 1, 1, 1, 0.04f }; // a window's title bar
			pod::Vector4f accent = { 0.9f, 0.6f, 0.2f, 1 }; // an edge, what is chosen: a check, a slider's fill, the caret
			pod::Vector4f text = { 0.86f, 0.87f, 0.9f, 1 };
			pod::Vector4f dim = { 0.55f, 0.57f, 0.62f, 1 }; // what can't be used, a hint
			pod::Vector4f lit = { 0.9f, 0.6f, 0.2f, 1 }; // the text of what is lit (a plain button)
			pod::Vector4f button = { 1, 1, 1, 0.06f };
			pod::Vector4f hover = { 1, 1, 1, 0.12f };
			pod::Vector4f press = { 0.9f, 0.6f, 0.2f, 0.35f };
			pod::Vector4f field = { 0, 0, 0, 0.35f }; // what is typed into, a box to check, a track
			pod::Vector4f selection = { 0.9f, 0.6f, 0.2f, 0.35f }; // a chosen row's
			pod::Vector4f chosen = { 1, 1, 1, 1 }; // its text
			pod::Vector4f light = { 1, 1, 1, 0.25f }, shade = { 0, 0, 0, 0.5f }; // a bevel's edges
			limen::stl::string font = "Coolvetica.ttf", mono = "consola.ttf"; // in data/fonts
			int face = -1, monoFace = -1; // theirs (limen::gui::font), -1: the Gui's own
			float size = 18.0f; // text, Gui pixels
			float pad = 8.0f; // inside a control
			float edge = 2.0f; // an accent's width, a bevel's
			float round = 0.0f; // a panel's corners (a window's)
			float roundControl = 0.0f; // a control's (a button's, a field's)
			float bar = 8.0f; // a scroll bar's width
			// a part drawn from an image instead (its corners kept, its edges and middle stretched): panel, window, button (.hover, .press, .disabled), field, check, tab (.active), knob, grip, selection
			struct Part {
				limen::stl::string image;
				pod::Vector4f uv = { 0, 0, 1, 1 }; // of the image (0 to 1), or its pixels when they are past 1
				pod::Vector4f border = {}; // left, top, right, bottom: the image's pixels that are not stretched
				float scale = 1.0f; // a pixel of it, in Gui pixels
			};
			limen::stl::unordered_map<limen::stl::string, Part> images;
			const Part* image( const limen::stl::string& part ) const; // NULL: drawn by its colours
			// what a control makes as the keys or the mouse come to it, and as it is used: a file, or a sound script (`script:UI.Click`); none, silent
			struct { limen::stl::string move, use; } sounds;
		};
		// the default (engine.gui.skin, `gui skin <name>`)
		LIMEN_API const Skin& skin();
		// by name, read the first time it is asked for; "" or one that can't be read: the default
		LIMEN_API const Skin& skin( const limen::stl::string& name );
		LIMEN_API bool useSkin( const limen::stl::string& name ); // read again, as the default
		LIMEN_API Skin parseSkin( const ext::json::Value& json, const Skin& base = {} );
		// a skin's `scheme`: another program's look, read by the reader an importer registered for its extension (a Source game's .res), as a
		// skin's JSON its values are read over the file's; null when none can
		using SchemeReader = ext::json::Value (*)( const limen::stl::string& path );
		LIMEN_API void registerScheme( const limen::stl::string& extension, SchemeReader reader );
		LIMEN_API bool unregisterScheme( const limen::stl::string& extension );
		LIMEN_API ext::json::Value readScheme( const limen::stl::string& path );
		LIMEN_API limen::stl::vector<limen::stl::string> skins(); // those read

		enum class Dock : uint8_t { NONE, TOP, BOTTOM, LEFT, RIGHT, FILL };

		struct Panel;
		struct LIMEN_API Event {
			// click, double, press, release, drag (while pressed), context (a right click), enter, leave, wheel, select, back (Escape on a root's panel), step (Left, Right on what is chosen),
			// move (Up, Down on what is chosen: a list's rows; not taken, the keys go to the next), change (a value), submit (Enter in a field), close (a window's), use (a list's row, twice)
			limen::stl::string type;
			pod::Vector2f mouse = {}; // Gui pixels
			float wheel = 0.0f; // a wheel's, a step's, a move's
			pod::Vector2f delta = {}; // a drag's, since the frame before
			ext::json::Value value; // a change's: what it is now
			bool keys = false; // from the keys, not the mouse
		};
		typedef std::function<void( Panel&, const Event& )> handler_t;

		// a node of a Gui: laid out in Gui pixels inside its parent each frame, drawn over it, the mouse given to the front-most under it
		struct LIMEN_API Panel {
			Panel();
			Panel( const Panel& ) = delete;
			Panel& operator=( const Panel& ) = delete;
			virtual ~Panel();

			limen::stl::string kind = "panel";
			limen::stl::string name = ""; // to be found by
			uint32_t id = 0; // while it lives (a script's handle holds it)
			Panel* parent = NULL;
			limen::stl::vector<Panel*> children; // its own, drawn in order (the last on top)

			// where: its pivot (a point of it, 0 to 1) at its anchor (a point of the parent's inside, 0 to 1), moved by `position`
			pod::Vector2f position = {};
			pod::Vector2f anchor = {};
			pod::Vector2f pivot = {};
			// how big: pixels, and a part of the parent's inside (1 is all of it); `fit` takes what its contents need where neither is set
			pod::Vector2f size = {};
			pod::Vector2f part = {};
			bool fit = false;
			float aspect = 0.0f; // the width over the height, where one side is unset (a square as tall as part of the screen)
			// or against an edge of what is left of the parent's inside, in the order they come (a bar at the top, a list filling the rest)
			Dock dock = Dock::NONE;
			pod::Vector4f margin = {}; // left, top, right, bottom: round it, when docked
			pod::Vector4f padding = {}; // inside it, round its children
			bool flow = false; // its children one after another, left to right, wrapped at its width (icons)
			float spacing = 0.0f; // between them
			bool scroll = false; // its children scroll up and down in it, a bar at its side when they are taller
			bool scrollX = false; // and across, a bar under them when they are wider ("scroll": "x", "both")
			float scrolled = 0.0f, scrolledX = 0.0f; // how far, pixels
			// docked, its edge toward the rest is dragged to size it (a side panel), between these (0: no end)
			bool resizable = false;
			pod::Vector2f limits = {};
			ext::json::Value menu; // its context menu's items (texts, or { text, value }): right-clicked, a `menu` event with what was chosen

			bool visible = true;
			bool enabled = true;
			bool usable() const { return enabled && ( !parent || parent->usable() ); } // it and what it is in are enabled (a disabled panel's children are too)
			bool mouse = true; // takes the mouse (or lets it through to what is under it)
			bool control = false; // shown only while the player has control (the cursor is hidden: a crosshair)
			float alpha = 1.0f; // and its children's
			float scale = 1.0f; // drawn about its pivot (not laid out so)
			pod::Vector4f color = { 1, 1, 1, 1 }; // a tint
			pod::Vector4f ground = { 0, 0, 0, 0 }; // what is behind it (a = 0: nothing, a < 0: the skin's, `ground: true`)
			pod::Vector4f border = { 0, 0, 0, 0 }; // an edge round it (a < 0: the skin's, `border: true`)
			float round = -1.0f; // its ground's corners, pixels (-1: the skin's for its ground, none for a colour)
			limen::stl::string skin = ""; // its and its children's ("": its parent's)
			limen::stl::string title = ""; // a window's, a tab's
			limen::stl::string tooltip = ""; // by the mouse, when it rests on it

			// laid out (the screen's, Gui pixels) and how it is with the mouse
			pod::Vector4f box = {};
			pod::Vector4f view = {}; // where its children are seen (inside its padding, its bar)
			float content = 0.0f, contentX = 0.0f; // how tall, how wide its children are
			bool hovered = false;
			bool pressed = false;
			bool selected = false; // by the keys
			bool keyed = false; // in the root the keys go to (the front modal one): there, what is not selected is not where they are
			pod::Vector4f drawn = {}; // where it was drawn (scaled), what the mouse is tested against
			// what it measured to in this layout, at a width: laying out asks it more than once (a tree of thousands of nodes)
			mutable struct { uint64_t frame = 0; float width = -1.0f; pod::Vector2f out = {}; } measuredNow[2]; // (`frame`: the layout's; two widths: a scroll's passes ask at its own and at none)

			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<handler_t>> handlers;
			ext::json::Value events; // a definition's, by event: hooks to call on its root's entity

			bool clip = false; // its children are cut to it
			// what it holds needs (text, an image's size) at a width (0: as wide as it likes), in Gui pixels
			virtual pod::Vector2f measure( float width = 0.0f ) const;
			pod::Vector2f measureChildren( float width ) const;
			// in a box (where it is laid out, scaled), its colours times `alpha`, its text `scale` times its size
			virtual void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const;
			virtual void drawOver( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const; // over its children (a scroll bar)
			// where its children go in its box (inside its padding, under a title bar)
			virtual pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const;
			virtual void arrange() {} // before its children are laid out (a tab's page shown)
			// the mouse: what can be seen or used (a ground, a button, a handler), not a bare container
			virtual bool takes() const;
			virtual bool grabs( const pod::Vector2f& point ) const; // a point that is its own, over its children (a scroll bar)
			// what it does with an event itself, before its handlers (a box is checked, a window moved); true: taken
			virtual bool act( const Event& event );
			virtual void blur() {} // the keyboard was taken from it
			virtual bool wraps() const { return false; } // a drag of it goes on past the window's edges (the mouse wrapped round: a number's)
			virtual bool typed() const { return false; } // what is typed goes to it while it has the keyboard (an entry)
			// can be chosen with the keys and used with Enter
			virtual bool focusable() const { return false; }
			// a property by name, as a definition or a script gives it
			virtual bool set( const limen::stl::string& key, const ext::json::Value& value );
			virtual ext::json::Value get( const limen::stl::string& key ) const;

			Panel* add( Panel* child ); // takes it
			void remove( Panel* child ); // and deletes it
			void clear(); // its children
			Panel* find( const limen::stl::string& name ); // it or under it
			Panel* at( const pod::Vector2f& point ); // the front-most under a point that takes the mouse
			void on( const limen::stl::string& type, const handler_t& handler );
			bool fire( const Event& event ); // false: nothing handled it
			pod::Vector4f toDrawn( const pod::Vector4f& laid ) const; // a box laid out in it, where it is drawn
		};
		// its skin: its own, its parent's, ..., the default
		LIMEN_API const Skin& skinOf( const Panel& panel );

		struct LIMEN_API Label : public Panel {
			limen::stl::string text = "";
			limen::gui::Style style = {}; // its size 0: the skin's; its colour a = 0: the skin's
			float align = 0.0f; // 0 left, 0.5 the middle, 1 right
			bool wrap = false; // at its width
			int reveal = -1; // how many of its characters are shown (a typewriter's), -1: all
			// what it measured last, and for what (text is measured a glyph at a time: a long list's rows are not each frame)
			struct Measured { limen::stl::string text; float width = -1.0f, size = 0.0f; int font = -1; bool wrap = false, mono = false; pod::Vector2f out = {}; };
			mutable Measured measured;

			Label() { kind = "label"; fit = true; style.size = 0.0f; style.color = { 0, 0, 0, 0 }; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			// its text as it is drawn at a width (0: none): lines
			limen::stl::vector<limen::stl::string> lines( float width ) const;
			limen::gui::Style styled( const Skin& skin ) const;
			void drawText( const Skin& skin, const pod::Vector4f& box, float alpha, float scale, const pod::Vector4f& colour ) const;
		};

		struct LIMEN_API Image : public Panel {
			limen::stl::string image = "";
			pod::Vector4f uv = { 0, 0, 1, 1 };
			limen::stl::string fill = "stretch"; // stretch, contain (all of it, its aspect kept), cover (all of the box)
			float turn = 0.0f; // degrees, about its pivot

			Image() { kind = "image"; fit = true; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		struct LIMEN_API Button : public Label {
			bool plain = false; // its text alone: hovered or chosen, an accent's edge beside it and its text lit
			limen::stl::string icon = ""; // an image beside its text, or all of it when it has none
			Button() { kind = "button"; align = 0.5f; }
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool focusable() const override { return usable() && visible; }
		};

		// a box to check, its text beside it
		struct LIMEN_API Checkbox : public Label {
			bool checked = false;
			Checkbox() { kind = "checkbox"; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			bool focusable() const override { return usable() && visible; }
		};

		// a number between two, dragged along a track: its text left of it, its value right
		struct LIMEN_API Slider : public Label {
			float value = 0.0f, min = 0.0f, max = 1.0f;
			int decimals = 2; // what it is rounded to, and shown with
			float label = 0.4f; // the part of its width its text takes (when it has one)
			bool sliding = false; // pressed on its track
			Slider() { kind = "slider"; }
			void to( float value ); // clamped, rounded: a change when it is another
			float step() const; // a wheel's, a key's
			pod::Vector4f track( const Skin& skin, const pod::Vector4f& box, float scale ) const; // where it is drawn in a box
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			bool focusable() const override { return usable() && visible; }
		};

		// a line typed into: clicked (or Enter on it), it has the keyboard until Enter, Escape or a click elsewhere
		struct LIMEN_API Entry : public Label {
			virtual void edited(); // its text was changed by what was typed: a change
			limen::stl::string hint = ""; // shown while it is empty
			size_t caret = 0; // bytes into its text
			bool numeric = false; // digits, a sign and a point only
			mutable float shift = 0.0f; // its text scrolled left to show the caret
			Entry() { kind = "entry"; }
			bool typing() const; // it has the keyboard
			void focus( bool typing );
			void insert( const limen::stl::string& typed ); // at the caret: a change
			virtual void key( const limen::stl::string& name, bool ctrl ); // BackSpace, Delete, Left, Right, Home, End, Enter (a submit), Escape
			bool typed() const override { return true; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			bool focusable() const override { return usable() && visible; }
		};

		// a panel with a title bar it is moved by, a box that closes it (hidden, unless something takes its `close`), and a corner it is sized by
		struct LIMEN_API Window : public Panel {
			bool closable = true, draggable = true, sizable = false;
			int grabbed = 0; // while pressed: 1 its title bar, 2 its corner
			Window() { kind = "window"; ground = { 0, 0, 0, -1 }; }
			float bar( const Skin& skin ) const; // its title bar's height
			pod::Vector4f closer( const Skin& skin, const pod::Vector4f& box, float scale ) const; // its close box in a box
			pod::Vector2f measure( float width = 0.0f ) const override;
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		// pages, one shown at a time, chosen by tabs (their titles) along its top; a page not `enabled` has no tab
		struct LIMEN_API Tabs : public Panel {
			int active = 0;
			Tabs() { kind = "tabs"; }
			void show( int index ); // a page by its index: a change when it is another
			float strip( const Skin& skin ) const; // its tabs' height
			limen::stl::vector<pod::Vector4f> tabs( const Skin& skin, const pod::Vector4f& box, float scale ) const; // each page's tab in a box
			pod::Vector2f measure( float width = 0.0f ) const override;
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void arrange() override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool focusable() const override { return usable() && visible && children.size() > 1; } // (the keys step along its tabs)
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		// rows to choose one of (`items`: texts, [ cells ], or { text | cells, value, and a row's own keys: icon, height, ... }), scrolled; with `columns`, a
		// header that sorts them by one
		struct LIMEN_API List : public Panel {
			struct Column { limen::stl::string title; float size = 0.0f, part = 0.0f; }; // its width: pixels, a part, or a share of what is left
			int chosen = -1;
			limen::stl::vector<Column> columns;
			int sorted = -1; // the column, -1: as they came
			bool descending = false;
			bool revealing = false; // its chosen row was set before it was laid out: scrolled to show it once it is
			List() { kind = "list"; scroll = true; ground = { 0, 0, 0, -1 }; }
			limen::stl::vector<Panel*> rows() const;
			void choose( int index, bool tell = true, bool keys = false ); // a change, when told
			void reveal( int index ); // scrolled to show it
			void arrange() override;
			void sort( int column, bool descending ); // its rows, by a column's cells (numbers as numbers)
			float header( const Skin& skin ) const; // its header's height (0: no columns)
			limen::stl::vector<pod::Vector2f> spans( float width ) const; // each column's x and width, in a width
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool focusable() const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};
		struct LIMEN_API Row : public Label {
			ext::json::Value value; // what it stands for
			limen::stl::vector<limen::stl::string> cells; // a column's each (its text is the first)
			limen::stl::string icon = ""; // an image before its text (a game's, a save's picture), as tall as the row, in a 16:9 box
			Row() { kind = "row"; dock = Dock::TOP; }
			int index() const; // in its list
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		// nodes in nodes, opened and closed, one chosen (`items`: { text, value, open, children: [...] }), scrolled
		struct LIMEN_API Node;
		struct LIMEN_API Tree : public Panel {
			uint32_t chosen = 0; // the node's id
			Tree() { kind = "tree"; scroll = true; ground = { 0, 0, 0, -1 }; }
			Node* node() const; // the chosen one
			limen::stl::vector<Node*> shown() const; // its nodes as they are seen, top to bottom (those of an open one)
			void choose( Node* node, bool tell = true, bool keys = false );
			void reveal( Node* node );
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool focusable() const override { return usable() && visible && !children.empty(); }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};
		struct LIMEN_API Node : public Label {
			ext::json::Value value;
			bool open = false;
			Node() { kind = "node"; dock = Dock::TOP; }
			Tree* tree() const;
			bool branches() const; // it has nodes
			float line( const Skin& skin ) const; // its own row's height
			pod::Vector2f measure( float width = 0.0f ) const override;
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void arrange() override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		struct Root;
		// one of its items (as a list's), chosen from a list that opens under it, over everything
		struct LIMEN_API Dropdown : public Label {
			ext::json::Value items;
			int chosen = -1;
			limen::stl::string hint = ""; // shown when none is
			Root* popup = NULL; // while it is open
			Dropdown() { kind = "dropdown"; }
			~Dropdown();
			void open( bool keys = false );
			void close();
			void choose( int index, bool tell = true );
			limen::stl::string shown() const; // the chosen item's text
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
			bool focusable() const override { return usable() && visible; }
		};

		// a number dragged across (and on past the window's edges) or typed into, clicked: unbounded unless its `min` is under its `max`
		struct LIMEN_API Number : public Entry {
			double value = 0.0;
			double min = 0.0, max = 0.0;
			float speed = 0.01f; // a pixel's, dragged (Shift: a tenth, Ctrl: ten times)
			int decimals = -1; // shown with, -1: as few as it needs (4 figures)
			bool integer = false;
			limen::stl::string label = ""; // at its left (a vector's X, Y, Z)
			pod::Vector4f labelColor = { 0, 0, 0, 0 }; // a = 0: the skin's dim
			bool held = false; // pressed, not typed into
			float moved = 0.0f; // how far it has been dragged
			Number() { kind = "number"; numeric = true; align = 0.5f; }
			void to( double value, bool tell = true ); // clamped, rounded: a change when it is another
			limen::stl::string shown() const;
			void commit(); // what was typed, as its value
			void edited() override {}
			void blur() override;
			void key( const limen::stl::string& name, bool ctrl ) override; // (Escape: what was typed let go)
			bool wraps() const override { return held; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};
		// numbers side by side (a position: X, Y, Z), told as one; `value` an array of them
		struct LIMEN_API Vector : public Panel {
			ext::json::Value settings; // what its numbers are given (speed, decimals, min, max)
			Vector() { kind = "vector"; }
			limen::stl::vector<Number*> numbers() const;
			void resize( size_t count );
			void arrange() override;
			pod::Vector2f measure( float width = 0.0f ) const override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};
		// a colour: a swatch that opens a picker over everything, and its components (`hdr`: past 1, `alpha`: a fourth)
		struct LIMEN_API Colour : public Panel {
			pod::Vector4f value = { 1, 1, 1, 1 };
			bool alpha = false, hdr = false;
			Root* popup = NULL;
			Colour() { kind = "colour"; }
			~Colour();
			void to( const pod::Vector4f& value, bool tell = true );
			void open();
			void close();
			pod::Vector4f swatch( const Skin& skin, const pod::Vector4f& box, float scale ) const;
			pod::Vector2f measure( float width = 0.0f ) const override;
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};
		// a colour's picker: its saturation and brightness across and down a square, its hue (and alpha) along bars
		struct LIMEN_API Picker : public Panel {
			uint32_t owner = 0; // its colour
			int grabbed = 0; // while pressed: 1 the square, 2 the hue, 3 the alpha
			float hue = 0.0f; // (kept: a grey has none of its own)
			Picker() { kind = "picker"; }
			void parts( const Skin& skin, const pod::Vector4f& box, float scale, pod::Vector4f& square, pod::Vector4f& hues, pod::Vector4f& alphas ) const;
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
		};
		// a header that opens and closes what is under it (`open`, `title`)
		struct LIMEN_API Section : public Panel {
			bool open = true;
			Section() { kind = "section"; dock = Dock::TOP; }
			float header( const Skin& skin ) const;
			pod::Vector2f measure( float width = 0.0f ) const override;
			pod::Vector4f inner( const Skin& skin, const pod::Vector4f& box ) const override;
			void arrange() override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool focusable() const override { return usable() && visible; }
			bool act( const Event& event ) override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		// how far along something is (0 to 1), its text over it
		struct LIMEN_API Progress : public Label {
			float value = 0.0f;
			Progress() { kind = "progress"; align = 0.5f; }
			pod::Vector2f measure( float width = 0.0f ) const override;
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool set( const limen::stl::string& key, const ext::json::Value& value ) override;
			ext::json::Value get( const limen::stl::string& key ) const override;
		};

		// imgui's widgets in it: `content` (its ImGui:: calls) each frame, in a window that is its box, drawn by the Gui where it is among the panels, in its skin's colours and font;
		// a context of its own, its popups kept in its box, the mouse while it is over it (or a press on it is held), the keys while a field of it is typed into (no imgui in the build: nothing)
		struct LIMEN_API Imgui : public Panel {
			std::function<void()> content;
			Imgui() { kind = "imgui"; }
			~Imgui();
			void draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const override;
			bool takes() const override { return visible && mouse; }
			bool act( const Event& event ) override;
			void blur() override;
			// an image file as ImGui::Image takes it
			static void* texture( const limen::stl::string& filename );
			struct State;
			mutable State* state = NULL;
		};

		// what a script holds of a panel: it is looked up by its id each time (gone: nothing)
		struct LIMEN_API PanelHandle { uint32_t id = 0; };

		// a panel of a kind, empty, or from a definition ({ kind, name, ..., children: [...] })
		LIMEN_API Panel* make( const limen::stl::string& kind );
		LIMEN_API Panel* make( const ext::json::Value& definition );
		inline Panel* make( const char* kind ) { return make( limen::stl::string( kind ) ); } // (a value can be made from text too)
		LIMEN_API Panel* find( uint32_t id );

		// places a tree in a box (Gui pixels): its own size from the box if it sets none, its children inside it
		LIMEN_API void layout( Panel& panel, const pod::Vector4f& inside );

		// a Gui: a tree held by something (an entity), drawn in order of its layer, then of its making
		struct LIMEN_API Root {
			Panel* panel = NULL;
			int layer = 0;
			bool modal = false; // takes the keys while it is shown (a menu): Up, Down, Enter, Escape; its controls sound as they are come to and used
			bool clicks = false; // not modal, its controls still sound as they are used (an editor's: not as the mouse comes to them)
			// a definition's event hook goes to this, with the panel and event
			std::function<void( Panel&, const Event&, const ext::json::Value& )> hook;
			uint32_t selected = 0; // the panel chosen with the keys
			std::function<void()> dismiss; // a popup's: a press outside it closes it
			uint32_t owner = 0; // a popup's: what opened it (a press on that is not outside)
			~Root(); // (detached: what holds it deletes its panel)
		};
		LIMEN_API void attach( Root& root );
		LIMEN_API void detach( Root& root );
		LIMEN_API limen::stl::vector<Root*> roots();
		// the panels of every root: the mouse, the keys, layout, drawing (limen::gui::tick)
		LIMEN_API void panels();
		// whether the cursor is out, then every root's tree, a line a panel: its kind, name, laid-out box (Gui pixels), state (`gui panels`)
		LIMEN_API limen::stl::string describe();
		// the mouse is over a panel that takes it (a click is the Gui's, not the game's or the editor's)
		LIMEN_API bool hovering();
		LIMEN_API bool active(); // a panel is pressed, or a field typed into (a drag is going on: the editor's undo waits for it)
		// keeps a drag going past the window's edges (Blender's): the mouse at one goes on from the other; what it jumped by, in window pixels ({ 0, 0 }: it did not)
		LIMEN_API pod::Vector2i wrapMouse( int margin = 2 );
		// a list of items over everything, at a box (under it, or over it where the screen ends): a popup that a press outside, Escape or a choice closes
		LIMEN_API Root* popup( Panel& owner, const ext::json::Value& items, const pod::Vector4f& under, int chosen, const std::function<void( int )>& picked );
		// a modal Gui is shown (a menu): the player has no control, and the cursor is out
		LIMEN_API bool modal();
		LIMEN_API pod::Vector2f mouse(); // where it is, Gui pixels
		// a panel's animation of its properties to values over seconds ("linear", "smooth"), done once there
		LIMEN_API void animate( Panel& panel, const ext::json::Value& to, float seconds, const limen::stl::string& ease = "smooth", const std::function<void()>& done = {} );

		// an image file drawn into a box (from the image cache: loaded once)
		LIMEN_API void image( const pod::Vector4f& box, const limen::stl::string& filename, const pod::Vector4f& uv = { 0, 0, 1, 1 }, const pod::Vector4f& color = { 1, 1, 1, 1 }, float turn = 0.0f, const pod::Vector2f& pivot = { 0.5f, 0.5f } );
		LIMEN_API pod::Vector2f imageSize( const limen::stl::string& filename );
		// pixels (RGBA, a byte each) as an image of that name, drawn as a file's is; replaced under its name, the old one is kept to the end (a frame may draw it)
		LIMEN_API void image( const limen::stl::string& name, const uint8_t* rgba, const pod::Vector2ui& size );
		// triangles in the screen's pixels, not Gui pixels (what imgui lays out): a corner's place, its uv in `image` ("": none, its colour) and colour, cut to `clip` (the screen's pixels, w < 0: none) and to what is cut to now
		struct LIMEN_API Vertex { pod::Vector2f position, uv; pod::Vector4f color; };
		LIMEN_API void triangles( const limen::stl::vector<Vertex>& vertices, const limen::stl::vector<uint32_t>& indices, const limen::stl::string& image, const pod::Vector4f& clip );
	}
}
