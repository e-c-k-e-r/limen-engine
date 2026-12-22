#pragma once

#include <limen/config.h>
#include "universal.h"

#if LIMEN_ENV_LINUX
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>

// these macros interfere with other things
#ifdef Success
	#undef Success
#endif
#ifdef None
	#undef None
#endif

namespace spec {
	namespace x11 {
		class LIMEN_API Window : public spec::uni::Window {
		public:
			typedef void*					context_t;

		protected:
			Display*						m_display;
			int								m_screen;
			::Window						m_handle;
			GC								m_gc;
			XIM								m_xim;
			XIC								m_xic;
			context_t*						m_context;

			vector_t						m_lastSize;
			bool							m_keyRepeatEnabled;
			bool							m_keysDown[256] = {}; // by keycode: a press of a key that is down is a repeat
			bool							m_resizing;
			bool							m_mouseGrabbed;
			bool							m_syncParse;
			bool							m_asyncParse;

		public:
			LIMEN_API_CALL Window();
			LIMEN_API_CALL Window( const vector_t& size, const title_t& title = "Window" );
			~Window();

			void LIMEN_API_CALL create(const vector_t& size, const title_t& title = "Window");
			void LIMEN_API_CALL terminate();

			Display* LIMEN_API_CALL getDisplay() const; // x11 specific; the interface only carries getHandle
			handle_t LIMEN_API_CALL getHandle() const;
			vector_t LIMEN_API_CALL getPosition() const;
			vector_t LIMEN_API_CALL getSize() const;
			size_t LIMEN_API_CALL getRefreshRate() const;

			void LIMEN_API_CALL setPosition(const vector_t& position);
			void LIMEN_API_CALL centerWindow();
			void LIMEN_API_CALL setMousePosition(const vector_t& position);
			vector_t LIMEN_API_CALL getMousePosition();
			void LIMEN_API_CALL setSize(const vector_t& size);
			void LIMEN_API_CALL setTitle(const title_t& title);
			void LIMEN_API_CALL setIcon(const vector_t& size, uint8_t* pixels);
			void LIMEN_API_CALL setVisible(bool visibility);
			void LIMEN_API_CALL setCursorVisible(bool visibility);
			void LIMEN_API_CALL setKeyRepeatEnabled(bool state);
			void LIMEN_API_CALL setMouseGrabbed(bool state);

			void LIMEN_API_CALL requestFocus();
			bool LIMEN_API_CALL hasFocus() const;

			void LIMEN_API_CALL bufferInputs();
			void LIMEN_API_CALL processEvents();
			bool LIMEN_API_CALL pollEvents(bool block = false);
			void LIMEN_API_CALL grabMouse(bool state);

			void LIMEN_API_CALL toggleFullscreen(bool borderless = false);

			Native LIMEN_API_CALL native() const;

			void display();
			void blit( const uint32_t* argb, const vector_t& size );

		protected:
			bool LIMEN_API_CALL isKeyPressed_v( const limen::stl::string& key );
			pod::Vector2ui LIMEN_API_CALL getResolution_v();
		};
	}
	typedef spec::x11::Window Window;
}

#endif
