#pragma once

#include <limen/config.h>
#include "universal.h"

#ifdef LIMEN_ENV_UNKNOWN
namespace spec {
	namespace unknown {
		class LIMEN_API Window : public spec::uni::Window {
		public:
			typedef void* 							handle_t;
			typedef spec::uni::Window::title_t 		title_t;
			typedef spec::uni::Window::vector_t 	vector_t;
		
		protected:

		public:
		// 	C-tors
			LIMEN_API_CALL Window( spec::unknown::Window::handle_t ) {}
			LIMEN_API_CALL Window( const spec::unknown::Window::vector_t& size, const spec::unknown::Window::title_t& title = L"Window" ) {}
			/*virtual*/ void LIMEN_API_CALL create( const spec::unknown::Window::vector_t& size, const spec::unknown::Window::title_t& title = L"Window" ) {}
		// 	D-tors
			/*virtual*/ ~Window() {}
			void LIMEN_API_CALL terminate() {}
		// 	Gets
			spec::unknown::Window::handle_t LIMEN_API_CALL getHandle() const { return NULL; }
			Native LIMEN_API_CALL native() const { return {}; }
			/*virtual*/ spec::unknown::Window::vector_t LIMEN_API_CALL getPosition() const { return spec::unknown::Window::vector_t(0,0); }
			/*virtual*/ spec::unknown::Window::vector_t LIMEN_API_CALL getSize() const { return spec::unknown::Window::vector_t(0,0); }
		// 	Attribute modifiers
			/*virtual*/ void LIMEN_API_CALL setPosition( const spec::unknown::Window::vector_t& position ) {}
			/*virtual*/ void LIMEN_API_CALL centerWindow() {}
			/*virtual*/ void LIMEN_API_CALL setMousePosition( const spec::unknown::Window::vector_t& position ) {}
			/*virtual*/ void LIMEN_API_CALL setSize( const spec::unknown::Window::vector_t& size ) {}
			/*virtual*/ void LIMEN_API_CALL setTitle( const spec::unknown::Window::title_t& title ) {}
			/*virtual*/ void LIMEN_API_CALL setIcon( const spec::unknown::Window::vector_t& size, uint8_t* pixels ) {}
			/*virtual*/ void LIMEN_API_CALL setVisible( bool visibility ) {}
			/*virtual*/ void LIMEN_API_CALL setCursorVisible( bool visibility ) {}
			/*virtual*/ void LIMEN_API_CALL setKeyRepeatEnabled( bool state ) {}
			/*virtual*/ void LIMEN_API_CALL setMouseGrabbed( bool state ) {}
		
			/*virtual*/ void LIMEN_API_CALL requestFocus() {}
			/*virtual*/ bool LIMEN_API_CALL hasFocus() const { return false; }
		// 	Update
			/*virtual*/ void LIMEN_API_CALL bufferInputs() {}
			/*virtual*/ void LIMEN_API_CALL processEvents() {}
		};
	}
	typedef spec::unknown::Window Window;
}
#endif