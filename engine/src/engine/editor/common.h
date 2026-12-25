#pragma once
// what the editor's files share: its state, the types its history and saves are made of, and what one part calls in another

#include <limen/engine/description/description.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/editor/editor.h>
#include <limen/engine/property/property.h>
#include <limen/engine/property/declared.h>
#include <limen/engine/io/io.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/init/init.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/window/window.h>
#include <limen/utils/debug/draw.h>
#include <limen/engine/gui/gui.h>
#include <limen/engine/gizmo/gizmo.h>
#include <limen/engine/gui/panel.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/draw.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/importer.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/graph/residency.h>
#include <limen/utils/mesh/algorithms.h>
#include <cfloat>
#include <climits>
#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/behavior.h>
#include <limen/engine/ext.h>
#include <limen/engine/scene/view.h>
#include <limen/engine/mapper/geom.h>
#include "../baking/behavior.h"

#include <atomic>
#include <cmath>
#include <ctime>

#if LIMEN_USE_IMGUI
namespace limen::editor::internal {
	constexpr float PI = 3.14159265358979f;
	constexpr float PITCH = PI * 0.5f - 0.001f; // straight up or down has no right vector

	// the camera, the mouse and the panels
	extern limen::Object* cameraEntity; // the editor's camera, created once
	extern limen::editor::Orbit orbit;
	struct Lens { float fov = 90.0f * PI / 180.0f; pod::Vector2f clip = { 0.1f, 0.0f }; bool ortho = false; };
	extern Lens lens; // from the player; far 0 is the reverse infinite projection the depth test expects; ortho is Numpad 5
	extern limen::gizmo::Gizmo gizmo;
	extern pod::Vector2i warped; // mouse wrap around the window edges while dragging handles; the handles follow the unwrapped position
	extern limen::stl::unordered_map<const void*, bool> held; // key states last frame, for presses
	extern limen::stl::string saveStatus; // result of the last save, add, duplicate or delete
	extern limen::gui::Root* gui; // the editor's panels
	// context.cpp: the context menu out of the editor (+context held, or its window open): the mouse free, a click on an entity its tabs in a window
	struct ContextMenu { bool up = false, clicked = false; };
	extern ContextMenu context;
	void contextTick();
	void contextClose();

	// Mapping mode (M): the scene's .geom map being edited, its grid and the tools' state
	struct Mapper {
		bool on = false;
		limen::stl::string file; // empty until a map is found
		size_t uid = 0; // the entity loading it
		pod::Geom geom; // current map
		limen::stl::vector<uint8_t> saved; // bytes as saved
		bool unsaved = false;
		float step = 0.5f; // grid step, metres, a power of two
		limen::stl::string material; // Shift+click paint
		pod::Vector4f color = { 1, 1, 1, 1 }; // new block colour; dev materials keep their own
		uint32_t choosing = 0; int32_t waited = 0; // object to select once rebuilt
		bool moving = false; limen::stl::vector<uint8_t> before; // object handle drag and the map before it
		struct { int phase = 0; pod::Vector3f from = {}, to = {}, at = {}; float height = 2.0f; int axis = 1; bool aimed = false; } block; // phase 1 ready (`at` where a press starts, if `aimed`), 2 base, 3 height; axis is the base's normal, y except in a side ortho view
		// Polygon and Walls tools (P, Shift+P): phase 1 points, closed on the first or with Enter; phase 2 height
		struct { int phase = 0; bool walls = false, closed = true; limen::stl::vector<pod::Vector3f> points; pod::Vector3f at = {}; float height = 2.0f; int axis = 1; } outline; // axis as the Block tool's
		float height = 0.0f; // the ground the tools draw on off the map's tops, and the grid's height (PageUp, PageDown: a grid step)
		// Cut (X): a plane through the point under the mouse on a mapped object `id`, facing `axis` (Tab turns it)
		struct { bool on = false, hit = false; int axis = 0; uint32_t id = 0; pod::Vector3f at = {}; } cut;
		// a click picks 0 objects, 1 vertices, 2 edges, 3 faces (keys 4, 1, 2, 3)
		int element = 0;
		float amount = 0.25f; // Extrude, Inset, Bevel and Thicken distance, metres
		bool lock = true; // texture lock: textures follow moved faces, as Hammer's
		// blend brush (V): paints vertex weights toward `weight` (Ctrl: toward 0), `strength` per frame at the centre fading to 0 at `radius` metres; one undo per stroke
		struct { bool on = false, stroking = false, hit = false; float weight = 1.0f, radius = 1.0f, strength = 0.2f; pod::Vector3f at = {}, normal = {}; } brush;
		uint32_t slices[2] = { 2, 2 }; // Slice grid
		uint32_t picked = 0;
		uint32_t previous = 0, current = 0; // last two selected objects, a boolean's operands
		limen::stl::vector<int32_t> chosen;
		uint32_t hovered = 0; int32_t hover = -1;
		// element handle drag: vertices at the start in object space and the map before; an extrude not moved is undone
		struct { bool on = false, extruded = false; limen::stl::vector<int32_t> vertices, walls; limen::stl::vector<pod::Vector3f> from; pod::Transform<> start; pod::Geom before; limen::stl::vector<std::pair<int32_t, pod::PolyMesh::Mapping>> locked; } shaping;
	};
	extern Mapper mapper;
	extern const char* pageToShow; // the sidebar's page to turn to at the next sync (Build mode's as it starts, the scene's as it ends)
	extern const char* inspectToShow; // the same of the inspector's (Edit, Entity, Materials)

	// bodies a click can hit: not trigger volumes, which are boxes around what is in them
	constexpr uint32_t CLICKED = pod::Collider::CATEGORY_ALL & ~pod::Collider::CATEGORY_TRIGGER;
	// the selected skinned model's bones have entities while it is selected: the editor's handles on them, limen::animator::attach
	extern size_t handledUid;
	// selection display (`engine.editor.selection`): its shape, an outline (the renderer's `outline` post pass), or both
	enum class Look : int32_t { SHAPE, OUTLINE, BOTH };
	// engine.editor settings: whether F1 opens the editor, the selection display (what can be added is the spawn menu's, Q)
	struct EditorSettings {
		bool enabled = false;
		Look selection = Look::OUTLINE;
		static const limen::property::Table& properties() {
			using Self = EditorSettings;
			static const auto table = limen::property::table<Self>( "editor", {
				LIMEN_PROPERTY( enabled, "enabled", "F1 opens the editor" ),
				LIMEN_PROPERTY( selection, "selection", "selection display: shape, outline, or both" ).named( { { "shape", (int64_t) Look::SHAPE }, { "outline", (int64_t) Look::OUTLINE }, { "both", (int64_t) Look::BOTH } } ),
			} );
			return table;
		}
	};
	extern EditorSettings editorSettings;
	extern size_t outlineCount;

	// identity of what is changed: its persistent ID (limen::description::idOf), stable across region respawns and node reorders; else, for what the game or a
	// script made (a spawn too: its ID is a save's, never a file's), its uid (edited live, never saved); a node without an ID of its own (a repeated ID) by
	// its root's uid and node index while the root exists
	struct Key {
		limen::stl::string id;
		size_t uid = 0; // no ID: the entity's, or the root's for a node
		int32_t node = -1;
		bool operator==( const Key& other ) const { return id == other.id && uid == other.uid && node == other.node; }
		bool operator!=( const Key& other ) const { return !( *this == other ); }
		size_t hash() const { size_t seed = 0; limen::hash( seed, id, uid, node ); return seed; }
	};
	extern limen::stl::unordered_map<limen::stl::string, size_t> uidById; // last entity seen for an ID, looked at first
	// where a key is now: its entity (none while its region is away or once deleted); for a node, the topmost root, the node IDs down from it (nested
	// instances: the outer node's, then its own), and while they exist its own instance root and node index
	struct Place {
		limen::Object* entity = NULL;
		limen::Object* top = NULL;
		limen::stl::vector<limen::stl::string> nodes;
		limen::Object* root = NULL;
		int32_t index = -1;
		bool isNode() const { return top != NULL; }
	};
	// where a change is written: a file and the IDs down to its entry (a file's entities; for a node, where its topmost root is said, then the node deltas);
	// no IDs means the file as a whole
	struct Target {
		limen::stl::string file;
		limen::stl::vector<limen::stl::string> at; // entity IDs in the file
		limen::stl::vector<limen::stl::string> nodes; // node IDs, for a node
		limen::stl::string name; // a node's
		limen::stl::string why; // why there is no file
		bool node() const { return !nodes.empty(); }
	};
	// an entity's edits: its transform and changed properties as loaded (for revert), which properties were set or reset (for save), a node's delta as loaded
	struct Edits {
		pod::Transform<> transform;
		bool moved = false;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::vector<uint8_t>>> loaded; // codec bytes by property name
		limen::stl::vector<limen::stl::string> reset; // back to what is under it: the key is removed on save, not set
		std::shared_ptr<const limen::description::Description> delta;
		bool resets( const limen::stl::string& name ) const { return std::find( reset.begin(), reset.end(), name ) != reset.end(); }
		// properties written on save: those changed and not reset
		limen::stl::vector<limen::stl::string> sets() const { limen::stl::vector<limen::stl::string> out; for ( const auto& p : loaded ) if ( !resets( p.first ) ) out.emplace_back( p.first ); return out; }
	};
	extern limen::stl::unordered_map<Key, Edits> edits;
	// roots whose import table an edit changed (a material delta, a grid, a filter): made again from their model, as they now say, once nothing is held
	extern limen::stl::unordered_set<size_t> rebuilds;
	extern size_t rebuilt; // how many were, for what lists their parts
	// history (Ctrl+Z, Ctrl+Y): an entity's state before and after one action (a handle drag, a field edit, a console set, a revert)
	struct State {
		pod::Transform<> transform;
		bool held = false; // a bone held where it was posed
	};
	// how to remake an added or deleted entity: a file entity's description and the layers over it, a child file as its listing lists it, or a node's delta;
	// its parent, and where a save writes or removes it
	struct Recipe {
		std::shared_ptr<const limen::description::Description> description; limen::stl::vector<const limen::description::Description*> over;
		limen::stl::string scope; // what its ID is in: an added entity's file
		limen::description::Child child;
		std::shared_ptr<const limen::description::Description> delta; bool node = false;
		Key parent;
		Target target;
		bool hasState = false; State state; // as it was
		struct Descendant;
		limen::stl::vector<Descendant> descendants; // a file's or an add's, parents first, taken out and made again with it
	};
	struct Recipe::Descendant { limen::stl::string id; Recipe recipe; };
	// a property's codec bytes before and after, and whether it was reset (removed on save): what an undo or a redo sets
	struct Swap { limen::stl::string name; limen::stl::vector<uint8_t> before, after; bool resetBefore = false, resetAfter = false; };
	// an undo or redo of a node detached with its region (alive, out of the scene, not respawned from its delta), applied once it is back
	struct OnReturn {
		size_t root = 0; int32_t index = -1;
		bool moved = false; State state;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::vector<uint8_t>>> properties;
	};
	extern limen::stl::unordered_map<Key, OnReturn> onReturn;
	struct Change {
		enum Kind : uint8_t { CHANGED, ADDED, REMOVED, MAPPED } kind = CHANGED;
		Key key;
		State before, after;
		limen::stl::vector<Swap> properties;
		struct { std::shared_ptr<const limen::description::Description> before, after; } delta; // a node's delta, what it is respawned with
		bool moved = false;
		Recipe recipe; // an add's or a delete's
		struct { limen::stl::string file; limen::stl::vector<uint8_t> before, after; } mapBytes; // the map's bytes; a map add's file
	};
	// by ID, what a save must write: entities to add (or restore after a saved delete) and entities to remove
	extern limen::stl::unordered_map<limen::stl::string, Recipe> added, removed;
	extern limen::stl::vector<Change> undos, redos;
	extern Change pending;
	extern bool open;
	limen::stl::vector<const limen::description::Description*> layersUnder( limen::Object& entity );
	// a table's struct as the layers under an entity's own set it over its defaults; none for a script's table, which no description holds
	struct InheritedTable {
		const limen::property::Table& table;
		const std::align_val_t align;
		void* at = NULL;
		InheritedTable( limen::Object& entity, const limen::property::Table& table ) : table( table ), align( std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) ) {
			if ( !table.construct ) return;
			at = ::operator new( table.size, align );
			table.construct( at );
			limen::description::load( layersUnder( entity ), table, at );
		}
		~InheritedTable() { if ( at ) { table.destroy( at ); ::operator delete( at, align ); } }
		InheritedTable( const InheritedTable& ) = delete;
		InheritedTable& operator=( const InheritedTable& ) = delete;
	};
	// a file as a save would write it: its text (the map's bytes), and a description's struct
	struct Unsaved { limen::stl::string text; std::shared_ptr<const limen::description::Description> description; };

	// the sidebar's pages
	// panel lookup by name is cached: the outline can hold thousands of panels
	extern limen::stl::unordered_map<limen::stl::string, uint32_t> widgetIds;
	// the outline: entities by parent from the graph snapshot, or a name-filtered list; rebuilt on change, open nodes kept open
	struct OutlineState { size_t signature = 0, chosen = 0, reveal = 0; limen::stl::string filter; bool built = false; };
	extern OutlineState outlineFor;
	// the inspector: the selection's name, file, transform, a section per property table, and the rest of its metadata, editable
	// a row's widget and metadata path; `declared` is how many path keys name a property, 0 for plain JSON; a property row also has its label and reset button
	// `inherited`: the codec bytes a reset restores, from the layers (inheritedOf); without it, the table default
	struct Bound { uint32_t id = 0; limen::stl::vector<limen::stl::string> path; size_t declared = 0; uint32_t label = 0, reset = 0; bool inherits = false; limen::stl::vector<uint8_t> inherited; };
	extern limen::stl::vector<Bound> inspectorRows;
	extern limen::stl::unordered_set<limen::stl::string> openPaths; // open metadata sections
	extern pod::Vector3f degrees; // held while dragged: deriving them back from the rotation flips near right angles
	// Bake (the World tab): bakes lightmaps for the selection's model, else the scene's own, else its first, using the scene's `bake.*` properties, saved like any change
	// an limen::BakingBehavior baker renders the scene as drawn now, its drawing rebuilt for baking if needed; once the lightmaps are written the scene reloads to use them
	struct Baking { size_t baker = 0, layers = 0; limen::stl::string dir, output, result; size_t started = 0; bool reload = false; size_t owner = 0; bool restore = false, enabledBefore = false; };
	extern Baking baking;
	// a tab's rows for the scene's properties starting with a prefix; rebuilt for a new scene, and as the inspector's are when their shape changes
	struct Rows { size_t uid = 0, shape = 0; limen::stl::vector<Bound> rows; };
	extern Rows bakeRows, exportRows;
	extern limen::stl::string exportResult;
	extern int exportPending; // 1: the scene, 2: the selection as a prefab

	// editor.cpp: the editor's state, its camera and keys, the selection, and the engine's entry points
	float reach();
	bool pressed( const limen::inputs::state_t& key );
	void place();
	void lookAlong( const pod::Vector3f& forward );
	bool lookAlong( const limen::stl::string& name );
	limen::stl::string dotted( const limen::stl::vector<limen::stl::string>& path );
	limen::stl::string sceneName();
	limen::Object* inScene( size_t uid );
	bool nodeOf( limen::Object& entity, limen::Object*& owner, int32_t& index );
	limen::Object* selection();
	void choose( limen::Object* entity );
	pod::Vector2f viewport();
	limen::gizmo::View view();
	pod::Ray rayAt( const pod::Vector2i& at );
	pod::Vector3f onScreen( const pod::Vector3f& point );
	pod::Transform<> worldOf( limen::Object& entity );
	void put( limen::Object& entity, const pod::Transform<>& world );
	void frame();
	limen::stl::string status();

	// viewport.cpp: what the viewport draws over the scene (grid, marks, shapes, outlines, bones) and what a click in it hits
	void grid();
	void findJoints();
	limen::Object* pick( const pod::Vector2i& at );
	void handleBones( limen::Object* root );
	void findSkeleton();
	void drawSkeleton();
	void handlePointer( const pod::Vector2i& mouse, bool panel, bool snapping );
	void box( const pod::AABB& bounds, const pod::Vector4f& colour );
	void shape( const pod::PhysicsBody& body, const pod::Vector4f& colour );
	size_t outline( limen::Object* chosen );
	void marks();

	// edits.cpp: what an edit is kept as: an entity's key, its place in the files, the deltas over what was loaded, the edits waiting for a save
	Key keyOf( limen::Object& entity );
	bool under( limen::Entity& root, const limen::Entity* entity );
	Place placeOf( const Key& key );
	limen::Object* entityOf( const Key& key );
	std::shared_ptr<const limen::description::Description> deltaOf( const Place& place );
	std::shared_ptr<const limen::description::Description> deltaOf( const Key& key );
	limen::stl::vector<uint8_t> deltaBytesOf( const limen::description::Description& d );
	bool same( const std::shared_ptr<const limen::description::Description>& a, const std::shared_ptr<const limen::description::Description>& b );
	limen::description::Description deltaCopy( const Key& key );
	void setDelta( const Key& key, std::shared_ptr<const limen::description::Description> delta );
	limen::stl::string sourceOf( const limen::Object& entity );
	bool entryOf( const limen::stl::string& id, limen::stl::string& file, limen::stl::vector<limen::stl::string>& at );
	Edits& editsOf( const Key& key, limen::Object* entity );
	Edits& editsOf( limen::Object& entity );
	void queueRebuild( limen::Object& entity, const limen::stl::string& name );
	void keepLoaded( Edits& edit, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before );
	void recordMove( limen::Object& entity, const pod::Transform<>& before );
	void revert( limen::Object& entity );

	// undo.cpp: history (Ctrl+Z, Ctrl+Y), and adding, duplicating and deleting entities
	size_t toSave();
	State stateOf( limen::Object& entity );
	bool same( const State& a, const State& b );
	void restore( limen::Object& entity, const State& state );
	void commit();
	void begin( limen::Object& entity, const State* before = NULL );
	void markMoving();
	void touchProperty( limen::Object& entity, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before );
	void step( bool back );
	void putBack();
	void revertChange( limen::Object& entity );
	limen::stl::string sceneFile();
	limen::stl::string directoryOf( const limen::stl::string& file );
	limen::stl::string stemOf( const limen::stl::string& file );
	limen::stl::string unusedFile( const limen::stl::string& dir, const limen::stl::string& stem );
	limen::stl::string listingOf( limen::Object& entity, limen::description::Child* as = NULL );
	uint32_t highestIdIn( const limen::stl::string& file );
	void remember( Change&& change );
	void rekey( const limen::stl::string& from, const limen::stl::string& to );
	limen::Object* add( limen::description::Description description, limen::Object* under = NULL );
	limen::stl::string addTemplate( const limen::stl::string& file );
	limen::stl::string addModel( const limen::stl::string& uri, bool mounted );
	limen::stl::string duplicate( limen::Object& entity );
	limen::description::Description* entryIn( limen::description::Description& file, const Target& t, bool make );
	bool savesNothing( const Key& key, limen::Object* entity, const Edits& edit );
	limen::stl::string discard( limen::Object& entity );

	// map.cpp: the mapper (M): the scene's .geom map, its tools, picking its elements and dragging them
	limen::stl::vector<uint8_t> bytesOf( const pod::Geom& geom );
	limen::Object* findMap();
	bool ensureMap( limen::stl::string& why );
	void rebuild();
	limen::stl::string mapEdit( const std::function<limen::stl::string()>& change, const char* merge = NULL );
	void mapTo( const limen::stl::string& file, const limen::stl::vector<uint8_t>& bytes );
	uint32_t mappedId( limen::Object& entity );
	void commitMapMove( limen::Object& entity );
	limen::stl::string mapBlock( const pod::Vector3f& lo, const pod::Vector3f& hi, bool room );
	limen::stl::string mapOutline( const limen::stl::vector<pod::Vector3f>& points, bool walls, bool closed, float height, int axis );
	limen::stl::string mapDelete( uint32_t id );
	limen::stl::string mapDuplicate( uint32_t id );
	limen::stl::string mapPaint( uint32_t id, const limen::stl::vector<int32_t>& faces, const limen::stl::string& material );
	void mapMode( bool on );
	void mapTool( int tool );
	int mapToolOf();
	bool booleanPair();
	limen::stl::string mapStatus();
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press );
	void mapTick();
	uint32_t mapRay( const pod::Ray& ray, int32_t& face, float& t, pod::Vector3f& normal );
	pod::Transform<> worldOfMapped( uint32_t id );
	pod::Vector3f worldAt( const pod::Transform<>& world, const pod::Vector3f& p );
	pod::Vector3f localAt( const pod::Transform<>& world, const pod::Vector3f& p );
	limen::stl::vector<int32_t> chosenVertices( const pod::PolyMesh& mesh );
	void keepChosen();
	bool elementPivot( pod::Transform<>& pivot );
	void mapElement( int element );
	void alignFaces( pod::Geom::Object& object, const limen::stl::vector<int32_t>& faces );
	void brushDab( float target );
	void endBrushStroke();
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping );

	// map_ops.cpp: the mapper's operations on chosen elements and objects: extrude to slice, boolean, cut, mirror, converting a model
	limen::stl::string mapShapeOp( const limen::stl::string& op, const pod::Vector3f& offset = {}, float t = 0.5f, const char* merge = NULL );
	limen::stl::string mapConvert( limen::Object& chosen );
	limen::stl::string mapBoolean( uint32_t a, uint32_t b, int op );
	uint32_t mapTarget();
	limen::stl::string mapObjectOp( const limen::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep, uint32_t id = 0 );
	bool mapCutTool( const pod::Vector2i& mouse, bool panel, bool press );
	void drawCut();
	limen::stl::string mapCut( int axis );
	limen::stl::string mapMirror( int axis );

	// commands.cpp: the `editor` console command, which the tests drive the editor through
	limen::stl::string meshVerb( const limen::stl::vector<limen::stl::string>& a );
	limen::stl::string command( const limen::stl::vector<limen::stl::string>& arguments );

	// properties.cpp: reading and setting an entity's properties by path, and what each layer under it says
	limen::stl::vector<limen::stl::string> pathOf( const limen::stl::string& text );
	ext::json::Value* memberAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path );
	std::pair<limen::stl::string, size_t> declaredOf( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where );
	limen::stl::string setDeclared( limen::Object& entity, const limen::stl::string& name, size_t depth, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value );
	bool inheritedOf( limen::Object& entity, const limen::stl::string& name, limen::stl::vector<uint8_t>& out, ext::json::Value* json = NULL, const InheritedTable* under = NULL );
	void resetTo( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const limen::stl::string& name );
	ext::json::Value get( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path );
	bool set( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value );
	bool assign( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value );
	void describeTransform( limen::Object& entity, const Key& key, const Edits& edit );

	// save.cpp: saving: edits written back into the scene files they came from
	Target targetOf( const Key& key, limen::Object* entity );
	void putProperties( limen::description::Description& into, limen::Object& entity, const limen::stl::vector<limen::stl::string>& names, bool include = true );
	void putNodeEdits( limen::description::Description& into, limen::Object& root );
	bool shapeLike( ext::json::Value& json, const ext::json::Value& text, const limen::stl::string& folder );
	limen::stl::string packOf();
	limen::stl::string inPack( const limen::stl::string& file );
	limen::stl::string save( limen::stl::unordered_map<limen::stl::string, Unsaved>* into = NULL );

	// layout.cpp: the panels' layout, the top bar, the Map toolbar and tab, and wiring the widgets
	ext::json::Value parsed( const limen::stl::string& text );
	limen::gui::Panel* addPanel( limen::gui::Panel& into, const limen::stl::string& definition );
	void mix( size_t& seed, size_t value );
	void saveFromBar();
	void syncGui();

	// inspector.cpp: the Scene page: the outline and the inspector
	void syncOutline();
	size_t rowsShape( limen::Object& entity, const std::function<bool( const limen::property::Property& )>& shown = {} );
	void setPath( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value );
	limen::stl::string joined( const limen::stl::vector<limen::stl::string>& path );
	void field( limen::gui::Panel& into, const limen::stl::string& key, const ext::json::Value& value, const limen::stl::vector<limen::stl::string>& path, size_t declared, size_t owner, limen::stl::vector<Bound>& rows );
	void display( limen::gui::Panel& p, const ext::json::Value& value );
	bool numbersOf( const ext::json::Value& value );
	void tipped( limen::gui::Panel& p, const limen::stl::string& tip );
	limen::gui::Panel* controlOf( limen::gui::Panel& row, const limen::property::Property& property, const ext::json::Value& value, const char*& event );
	void propertyRow( limen::gui::Panel& into, const limen::property::Table& table, const void* object, const limen::property::Property& property, size_t owner = 0, limen::stl::vector<Bound>* rows = &inspectorRows, const InheritedTable* read = NULL );
	bool editing( const limen::gui::Panel* p );
	void syncInspector();
	void syncRows( limen::Object& entity, const limen::stl::vector<Bound>& rows );

	// materials.cpp: the Materials page: the selection's materials and material assets
	limen::Object* materialsOf( limen::Object& entity, limen::stl::vector<limen::stl::string>& keys );
	limen::stl::string materialAssetStatus();
	limen::stl::string openMaterialAsset( const limen::stl::string& path );
	limen::stl::string setMaterialAsset( const limen::stl::string& key, const limen::stl::string& value );
	limen::stl::string writeMaterialAsset( limen::stl::string to = "" );
	limen::stl::string newMaterialAsset( const limen::stl::string& to, const limen::stl::vector<limen::stl::string>& settings );
	void syncMaterials();

	// panels.cpp: the World page (Bake, Stream) and Settings
	void tableRows( Rows& rows, const char* container, const limen::stl::string& prefix, const limen::stl::vector<limen::stl::string>& only = {} );
	limen::Object* bakeTarget();
	limen::stl::string bake();
	limen::stl::string probes();
	pod::Vector3ui gridOf( limen::Object& owner );
	void setGrid( size_t axis, uint32_t cells );
	void syncBake();
	limen::stl::string reloadScene();
	limen::stl::vector<limen::stl::string> materialAssets();
	limen::stl::string materialName( const limen::stl::string& uri );
	void syncStream();
	void syncSettings();

	// export.cpp: exporting the scene or the selection as a prefab
	limen::stl::string convertBase();
	limen::stl::string exportScene();
	limen::stl::string exportPrefab( limen::stl::string folder = "ent://prefabs/" );
	void syncExport();
}
using namespace limen::editor::internal; // its files name these ::x, as when they were one file's

namespace limen::editor::internal {
	template<typename T = limen::gui::Panel> T* widget( const char* name ) {
		if ( !::gui || !::gui->panel ) return NULL;
		if ( auto it = ::widgetIds.find( name ); it != ::widgetIds.end() ) if ( auto* p = limen::gui::find( it->second ); p && p->name == name ) return (T*) p;
		auto* p = ::gui->panel->find( name );
		if ( p ) ::widgetIds[name] = p->id;
		return (T*) p;
	}
}
#endif
