#pragma once

#include "universal.h"

#if !LIMEN_USE_OPENGL || LIMEN_USE_OPENGL_GLDC
#include "unknown.h"
namespace spec {
	typedef spec::unknown::Context Context;
}
#else
// (windows.h's handles as it declares them: what includes this does not need it)
struct HDC__; struct HGLRC__;
namespace spec {
	namespace win32 {
		class LIMEN_API_VAR Context : public spec::uni::Context {
		public:
			typedef HDC__* 		dc_t;
			typedef HGLRC__* 	context_t;
		protected:
			Context::dc_t		m_deviceContext;
			Context::context_t 	m_context;
		public:
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings = Settings() );
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings, const Context::window_t& window );
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings, unsigned int width, unsigned int height );
			~Context();

			virtual void LIMEN_API_CALL terminate();

			virtual bool LIMEN_API_CALL makeCurrent();
			virtual void LIMEN_API_CALL setVerticalSyncEnabled(bool enabled);
			virtual void LIMEN_API_CALL display();
		protected:
			virtual void LIMEN_API_CALL create( uni::Context* shared );
		};
	}
	typedef spec::win32::Context Context;
}
#endif