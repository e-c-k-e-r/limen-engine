#pragma once

#include <uf/config.h>

#include <uf/utils/math/vector.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/string/string.h>
#include <uf/utils/memory/string.h>
#include <queue>

namespace spec {
	namespace uni {
		class UF_API Window {
		public:
			typedef void* 									handle_t;
			typedef void* 									context_t;
			typedef uf::stl::string 						title_t;
			typedef pod::Vector2i 							vector_t;

			struct Event {
				uf::Hooks::name_t name; // ugh
				pod::Hook::userdata_t payload;
			};
		protected:
			std::queue<Event> m_events;
			static Window* 										live; // most recently constructed window; static helpers forward to it
		public:
			void pushEvent( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload );
			template<typename T> void pushEvent( const uf::Hooks::name_t& name, const T& payload );
			void dispatchEvents();
			static bool focused;

			UF_API_CALL Window();

			// runtime backend selection: null window when uf::headless, OS window otherwise
			static Window* UF_API_CALL create_instance( const vector_t& size, const title_t& title );

			virtual UF_API_CALL ~Window();
			virtual void UF_API_CALL create( const vector_t& size, const title_t& title = "Window" ) = 0;
			virtual void UF_API_CALL terminate() = 0;

			virtual handle_t UF_API_CALL getHandle() const = 0;
			virtual vector_t UF_API_CALL getPosition() const = 0;
			virtual vector_t UF_API_CALL getSize() const = 0;
			virtual size_t UF_API_CALL getRefreshRate() const = 0;

			virtual void UF_API_CALL setPosition( const vector_t& position ) = 0;
			virtual void UF_API_CALL centerWindow() = 0;
			virtual void UF_API_CALL setMousePosition( const vector_t& position ) = 0;
			virtual vector_t UF_API_CALL getMousePosition() = 0;
			virtual void UF_API_CALL setSize( const vector_t& size ) = 0;
			virtual void UF_API_CALL setTitle( const title_t& title ) = 0;
			virtual void UF_API_CALL setIcon( const vector_t& size, uint8_t* pixels ) = 0;
			virtual void UF_API_CALL setVisible( bool visibility ) = 0;
			virtual void UF_API_CALL setCursorVisible( bool visibility ) = 0;
			virtual void UF_API_CALL setKeyRepeatEnabled( bool state ) = 0;
			virtual void UF_API_CALL setMouseGrabbed( bool state ) = 0;

			virtual void UF_API_CALL requestFocus() = 0;
			virtual bool UF_API_CALL hasFocus() const = 0;

			virtual void UF_API_CALL bufferInputs() = 0;
			virtual void UF_API_CALL processEvents() = 0;
			virtual bool UF_API_CALL pollEvents( bool block = false ) = 0;
			virtual void UF_API_CALL grabMouse( bool state ) = 0;
			virtual void UF_API_CALL toggleFullscreen( bool borderless = false ) = 0;
			virtual void UF_API_CALL display() = 0;
			// pixels drawn on the CPU (a renderer with no device of its own: the PVR backend's reference), 0xAARRGGBB row by row, onto the window (none: nothing)
			virtual void UF_API_CALL blit( const uint32_t* argb, const vector_t& size ) {}

			// what a renderer needs of the window to draw into it (a Vulkan surface, a GL context)
			struct Native {
				enum class Kind : uint8_t { Headless, X11, Win32, Dreamcast };
				Kind kind = Kind::Headless;
				void* display = NULL; // X11's Display*
				uintptr_t handle = 0; // X11's Window, Win32's HWND
			};
			virtual Native UF_API_CALL native() const = 0;
			// its native window recreated for another renderer (a swap) where the last one marked it for good (Win32: a pixel format is a window's once set): false where nothing is needed
			virtual bool UF_API_CALL remake() { return false; }

			// kept static so existing call sites survive; they forward to the live window's virtuals
			static bool UF_API_CALL isKeyPressed( const uf::stl::string& key );
			static pod::Vector2ui UF_API_CALL getResolution();
			// the live window (null when none); engine-side accessors don't get to hold client::window
			static Window* UF_API_CALL get();
		protected:
			virtual bool UF_API_CALL isKeyPressed_v( const uf::stl::string& key ) = 0;
			virtual pod::Vector2ui UF_API_CALL getResolution_v() = 0;
		};
	}
}

#include "universal.inl"