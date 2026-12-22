#pragma once

#include <limen/config.h>
#include "universal.h"

// these macros (from X11, pulled in by vulkan.h when the platform defines are set) interfere with other things
#ifdef Success
	#undef Success
#endif
#ifdef None
	#undef None
#endif

namespace spec {
	namespace null {
		// No windowing system; gives the engine a size to render at and
		// (when the driver supports it) a headless surface to render into
		class LIMEN_API Window : public spec::uni::Window {
		protected:
			vector_t					m_size;
			title_t						m_title;
			vector_t					m_mousePosition;

		public:
			LIMEN_API_CALL Window();
			LIMEN_API_CALL Window( const vector_t& size, const title_t& title = "Window" );
			~Window();

			void LIMEN_API_CALL create( const vector_t& size, const title_t& title = "Window" );
			void LIMEN_API_CALL terminate();

			handle_t LIMEN_API_CALL getDisplay() const;
			handle_t LIMEN_API_CALL getHandle() const;
			vector_t LIMEN_API_CALL getPosition() const;
			vector_t LIMEN_API_CALL getSize() const;
			size_t LIMEN_API_CALL getRefreshRate() const;

			void LIMEN_API_CALL setPosition( const vector_t& position );
			void LIMEN_API_CALL centerWindow();
			void LIMEN_API_CALL setMousePosition( const vector_t& position );
			vector_t LIMEN_API_CALL getMousePosition();
			void LIMEN_API_CALL setSize( const vector_t& size );
			void LIMEN_API_CALL setTitle( const title_t& title );
			void LIMEN_API_CALL setIcon( const vector_t& size, uint8_t* pixels );
			void LIMEN_API_CALL setVisible( bool visibility );
			void LIMEN_API_CALL setCursorVisible( bool visibility );
			void LIMEN_API_CALL setKeyRepeatEnabled( bool state );
			void LIMEN_API_CALL setMouseGrabbed( bool state );

			void LIMEN_API_CALL requestFocus();
			bool LIMEN_API_CALL hasFocus() const;

			void LIMEN_API_CALL bufferInputs();
			void LIMEN_API_CALL processEvents();
			bool LIMEN_API_CALL pollEvents( bool block = false );
			void LIMEN_API_CALL grabMouse( bool state );

			void LIMEN_API_CALL toggleFullscreen( bool borderless = false );

			Native LIMEN_API_CALL native() const { return {}; } // nothing to draw into

			void display();

		protected:
			bool LIMEN_API_CALL isKeyPressed_v( const limen::stl::string& key );
			pod::Vector2ui LIMEN_API_CALL getResolution_v();
		};
	}
}
