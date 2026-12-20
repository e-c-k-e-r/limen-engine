#pragma once

#include <uf/config.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/string.h>

namespace uf {
	namespace gui {
		// what the panels, imgui and overlays draw each frame, given to the renderer's overlay (uf::renderer::overlay)
		void UF_API initialize();
		void UF_API tick();
		void UF_API terminate();
		void UF_API lost(); // a restart: its textures went with the renderer, rebuilt as they are drawn (files read again, given pixels from what it kept)

		// immediate drawing: asked for each frame, in pixels from the top-left, drawn in the order asked (the last on top)
		struct UF_API Style {
			float size = 18.0f; // an em, in pixels
			pod::Vector4f color = { 1, 1, 1, 1 };
			bool mono = false; // the monospace font
			float outline = 0.0f; // a dark edge, 0 to 1
			int font = -1; // a face (uf::gui::font), -1: the proportional or the monospace one
		};
		// a font in data/fonts by its file (or a whole path), a face to draw in (Style::font); -1: no such file
		int UF_API font( const uf::stl::string& file );
		// what a Gui pixel is of the screen's (1.33 lays a 1440 high screen out as a 1080 one, its text rasterized at the size it is drawn): engine.gui.scale, a number or "auto" (the height over 1080), or `gui scale`
		float UF_API scale();
		void UF_API scale( float ); // 0: auto
		pod::Vector2f UF_API screen(); // in Gui pixels
		void UF_API rect( const pod::Vector4f& box, const pod::Vector4f& color ); // x, y, w, h
		// with round corners (their radius), or its edge alone (`width` > 0)
		void UF_API rounded( const pod::Vector4f& box, const pod::Vector4f& color, float radius, float width = 0.0f );
		void UF_API quad( const pod::Vector2f& a, const pod::Vector2f& b, const pod::Vector2f& c, const pod::Vector2f& d, const pod::Vector4f& color ); // its corners in order (a convex shape)
		// a box of a colour a corner (top left, top right, bottom right, bottom left), blended between them
		void UF_API gradient( const pod::Vector4f& box, const pod::Vector4f colors[4] );
		void UF_API line( const pod::Vector2f& a, const pod::Vector2f& b, float width, const pod::Vector4f& color );
		// from its top-left; returns the size it took
		pod::Vector2f UF_API text( const pod::Vector2f& at, const uf::stl::string& string, const Style& style = {} );
		pod::Vector2f UF_API measure( const uf::stl::string& string, const Style& style = {} );
		float UF_API lineHeight( const Style& style = {} );
		// what is drawn after is cut to the box, until unclip
		void UF_API clip( const pod::Vector4f& box );
		void UF_API unclip();
		pod::Vector4f UF_API clipping(); // what is cut to now (w < 0: nothing)
		// the frame's draws into the Gui pass (the end of the scene's tick)
		void UF_API flush();
		// a function that draws each frame (under the perf overlay and the console), by name; an empty one takes it away
		void UF_API overlay( const uf::stl::string& name, const std::function<void()>& draw );

		// the drop-down console (the backquote key): it has the keyboard while it is open
		namespace console {
			void UF_API tick();
			void UF_API show( bool open );
			bool UF_API opened();
		}
		// the frame and the threads' cost (F3): 0 off, 1 a panel, 2 and the last frame's zones a thread
		namespace perf {
			void UF_API tick();
			void UF_API show( int mode );
			int UF_API shown();
		}
	}
}
