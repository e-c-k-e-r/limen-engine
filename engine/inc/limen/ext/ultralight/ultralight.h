#pragma once

#include <limen/config.h>
#if LIMEN_USE_ULTRALIGHT

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/image/image.h>
#include <limen/utils/string/io.h>

#include <Ultralight/CAPI.h>

namespace pod {
	struct HTML {
		size_t uid = 0;
		ULView view;
		bool pending;
		limen::stl::string html;
		pod::Vector2ui size;
		struct {
			limen::stl::string load = "";
		} callbacks;
	};
}

namespace ext {
	namespace ultralight {
	//	extern LIMEN_API limen::stl::string resourcesDir;
		extern LIMEN_API uint8_t log;
		extern LIMEN_API double scale;

		void LIMEN_API initialize();
		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API terminate();

		pod::HTML LIMEN_API create( const limen::stl::string&, const pod::Vector2ui& );
		pod::HTML& LIMEN_API create( pod::HTML&, const limen::stl::string&, const pod::Vector2ui& );
		void LIMEN_API destroy( pod::HTML& );
		void LIMEN_API on( pod::HTML&, const limen::stl::string&, const limen::stl::string& );
		void LIMEN_API resize( pod::HTML&, const pod::Vector2ui& );
		void LIMEN_API input( pod::HTML&, const limen::stl::string& );
		pod::Image LIMEN_API capture( pod::HTML& );
	}
}
#endif