#pragma once

#include <limen/config.h>
#if LIMEN_USE_FREETYPE

#if LIMEN_ENV_DREAMCAST
	#include <ft2build.h>
#else
	#include <ft2build.h>
#endif
#include FT_FREETYPE_H 

#include <limen/utils/string/string.h>
#include <limen/utils/memory/vector.h>
#include <memory>

namespace ext {
	namespace freetype {
		class LIMEN_API Glyph {
		public:
			FT_Face face = nullptr;
			~Glyph();
		};
		bool LIMEN_API initialize();
		void LIMEN_API terminate();
		
		bool LIMEN_API initialize( ext::freetype::Glyph&, const limen::stl::string& );
		void LIMEN_API destroy( ext::freetype::Glyph& );
		
		void LIMEN_API setPixelSizes( ext::freetype::Glyph&, size_t );
		void LIMEN_API setPixelSizes( ext::freetype::Glyph&, size_t, size_t );
		void LIMEN_API setRenderMode( ext::freetype::Glyph&, FT_Render_Mode = FT_RENDER_MODE_NORMAL );
		
		bool LIMEN_API load( ext::freetype::Glyph&, uint64_t );
		bool LIMEN_API load( ext::freetype::Glyph&, const limen::stl::string& );
	}
}

#endif