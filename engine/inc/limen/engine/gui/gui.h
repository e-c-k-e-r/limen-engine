#pragma once

#include <limen/config.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/string.h>

namespace limen {
	namespace gui {
		// what the panels, imgui and overlays draw each frame, given to the renderer's overlay (limen::renderer::overlay)
		void LIMEN_API initialize();
		void LIMEN_API tick();
		void LIMEN_API terminate();
		void LIMEN_API lost(); // renderer restart: textures are rebuilt as drawn, files reread, given pixels from their retained copies

		// immediate drawing: asked for each frame, in pixels from the top-left, drawn in the order asked (the last on top)
		struct LIMEN_API Style {
			float size = 18.0f; // an em, in pixels
			pod::Vector4f color = { 1, 1, 1, 1 };
			bool mono = false; // the monospace font
			float outline = 0.0f; // a dark edge, 0 to 1
			int font = -1; // a face (limen::gui::font), -1: the proportional or the monospace one
			bool sharp = false; // rasterized at the size it is drawn whatever its size (a font of fine marks, a crosshair's dots: signed distances lose them)
		};
		// a font in data/fonts by its file (or a whole path), a face to draw in (Style::font); -1: no such file
		int LIMEN_API font( const limen::stl::string& file );
		// what a Gui pixel is of the screen's (1.33 lays a 1440 high screen out as a 1080 one, its text rasterized at the size it is drawn): engine.gui.scale, a number or "auto" (the height over 1080), or `gui scale`
		float LIMEN_API scale();
		void LIMEN_API scale( float ); // 0: auto
		pod::Vector2f LIMEN_API screen(); // in Gui pixels
		void LIMEN_API rect( const pod::Vector4f& box, const pod::Vector4f& color ); // x, y, w, h
		// with round corners (their radius), or its edge alone (`width` > 0)
		void LIMEN_API rounded( const pod::Vector4f& box, const pod::Vector4f& color, float radius, float width = 0.0f );
		void LIMEN_API quad( const pod::Vector2f& a, const pod::Vector2f& b, const pod::Vector2f& c, const pod::Vector2f& d, const pod::Vector4f& color ); // its corners in order (a convex shape)
		// a box of a colour a corner (top left, top right, bottom right, bottom left), blended between them
		void LIMEN_API gradient( const pod::Vector4f& box, const pod::Vector4f colors[4] );
		void LIMEN_API line( const pod::Vector2f& a, const pod::Vector2f& b, float width, const pod::Vector4f& color );
		// from its top-left; returns the size it took
		pod::Vector2f LIMEN_API text( const pod::Vector2f& at, const limen::stl::string& string, const Style& style = {} );
		pod::Vector2f LIMEN_API measure( const limen::stl::string& string, const Style& style = {} );
		float LIMEN_API lineHeight( const Style& style = {} );
		// what is drawn after is cut to the box, until unclip
		void LIMEN_API clip( const pod::Vector4f& box );
		void LIMEN_API unclip();
		pod::Vector4f LIMEN_API clipping(); // what is cut to now (w < 0: nothing)
		// the frame's draws into the Gui pass (the end of the scene's tick)
		void LIMEN_API flush();
		// a function that draws each frame (under the perf overlay and the console), by name; an empty one takes it away
		void LIMEN_API overlay( const limen::stl::string& name, const std::function<void()>& draw );
		// a short notice over everything until it fades: errors and warnings in the top right corner, the rest in the bottom right; the same
		// text again while it shows is counted, not stacked
		enum class Notice { INFO, WARN, FAIL }; // (not ERROR: windows.h defines it)
		void LIMEN_API notice( const limen::stl::string& text, Notice kind = Notice::INFO );
		// a line's words at the bottom middle for `seconds` (closed captions: Source's <clr:r,g,b> colours what follows, <cr> breaks it, its other
		// tags are dropped), the newest under the rest; and a hint, a line in the lower middle until taken away ("") or `seconds` pass (0: until then)
		void LIMEN_API caption( const limen::stl::string& text, float seconds );
		void LIMEN_API hint( const limen::stl::string& text, float seconds = 0.0f ); // (%+use%: the key bound to the action)
		// the screen faded with a colour over the scene: to it over `seconds`, held `hold` seconds then gone (or kept: `stays`); `in`: from it, held
		// first, then to nothing over `seconds` (Source's env_fade)
		void LIMEN_API fade( const pod::Vector4f& color, float seconds, float hold, bool in, bool stays = false );
		// what a scene put on the screen goes with it: its captions, its hint (and a fade, but one kept faded out: a level change's, until the next fades in)
		void LIMEN_API clearShown();

		// the drop-down console (the backquote key): it has the keyboard while it is open
		namespace console {
			void LIMEN_API tick();
			void LIMEN_API show( bool open );
			bool LIMEN_API opened();
		}
		// the frame and the threads' cost (F3): 0 off, 1 a panel, 2 and the last frame's zones a thread
		namespace perf {
			void LIMEN_API tick();
			void LIMEN_API show( int mode );
			int LIMEN_API shown();
		}
	}
}
