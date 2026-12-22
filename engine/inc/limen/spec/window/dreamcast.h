#pragma once

#include <limen/config.h>
#include "universal.h"
#include <kos.h>

#if LIMEN_ENV_DREAMCAST
namespace spec {
	namespace dreamcast {
		limen::stl::string malloc_stats( bool = false );
		limen::stl::string pvr_malloc_stats( bool = false );

		class LIMEN_API Window : public spec::uni::Window {			
		protected:
			spec::dreamcast::Window::context_t* 		m_context;
		public:
		// 	C-tors
			LIMEN_API Window();
			/*virtual*/ void LIMEN_API create( const spec::dreamcast::Window::vector_t& size, const spec::dreamcast::Window::title_t& title = "" );
		// 	D-tors
			/*virtual*/ ~Window();
			void LIMEN_API terminate();
		// 	Gets
			spec::dreamcast::Window::handle_t LIMEN_API getHandle() const;
			Native LIMEN_API native() const { return { Native::Kind::Dreamcast }; }
			/*virtual*/ spec::dreamcast::Window::vector_t LIMEN_API getPosition() const;
			/*virtual*/ spec::dreamcast::Window::vector_t LIMEN_API getSize() const;
			/*virtual*/ size_t LIMEN_API getRefreshRate() const;
		// 	Attribute modifiers
			/*virtual*/ void LIMEN_API setPosition( const spec::dreamcast::Window::vector_t& position );
			/*virtual*/ void LIMEN_API centerWindow();
			/*virtual*/ void LIMEN_API setMousePosition( const spec::dreamcast::Window::vector_t& position );
			/*virtual*/ spec::dreamcast::Window::vector_t LIMEN_API getMousePosition();
			/*virtual*/ void LIMEN_API setSize( const spec::dreamcast::Window::vector_t& size );
			/*virtual*/ void LIMEN_API setTitle( const spec::dreamcast::Window::title_t& title );
			/*virtual*/ void LIMEN_API setIcon( const spec::dreamcast::Window::vector_t& size, uint8_t* pixels );
			/*virtual*/ void LIMEN_API setVisible( bool visibility );
			/*virtual*/ void LIMEN_API setCursorVisible( bool visibility );
			/*virtual*/ void LIMEN_API setKeyRepeatEnabled( bool state );
			/*virtual*/ void LIMEN_API setMouseGrabbed(bool state);
		
			/*virtual*/ void LIMEN_API requestFocus();
			/*virtual*/ bool LIMEN_API hasFocus() const;
		// 	Update
			/*virtual*/ void LIMEN_API bufferInputs();
			/*virtual*/ void LIMEN_API processEvents();
			bool LIMEN_API isKeyPressed_v(const limen::stl::string&);
			bool LIMEN_API pollEvents( bool block = false );
		// 	Win32 specific functions
			void LIMEN_API registerWindowClass();
			void LIMEN_API processEvent(/*UINT message, WPARAM wParam, LPARAM lParam*/);
			void LIMEN_API grabMouse(bool state);
			
			void LIMEN_API setTracking(bool state);
			pod::Vector2ui LIMEN_API getResolution_v();
			void LIMEN_API toggleFullscreen( bool borderless = false );

			void LIMEN_API display();
		};
	}
	typedef spec::dreamcast::Window Window;
}
#endif