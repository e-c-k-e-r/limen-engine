#pragma once

#include <uf/config.h>
#if UF_USE_FREETYPE

#if UF_ENV_DREAMCAST
	#include <ft2build.h>
#else
	#include <ft2build.h>
#endif
#include FT_FREETYPE_H 

#include <uf/utils/string/string.h>
#include <uf/utils/memory/vector.h>
#include <memory>

namespace ext {
	namespace freetype {
		class UF_API Glyph {
		public:
			FT_Face face = nullptr;
			~Glyph();
		};
		bool UF_API initialize();
		void UF_API terminate();
		
		bool UF_API initialize( ext::freetype::Glyph&, const uf::stl::string& );
		void UF_API destroy( ext::freetype::Glyph& );
		
		void UF_API setPixelSizes( ext::freetype::Glyph&, size_t );
		void UF_API setPixelSizes( ext::freetype::Glyph&, size_t, size_t );
		void UF_API setRenderMode( ext::freetype::Glyph&, FT_Render_Mode = FT_RENDER_MODE_NORMAL );
		
		bool UF_API load( ext::freetype::Glyph&, uint64_t );
		bool UF_API load( ext::freetype::Glyph&, const uf::stl::string& );
	}
}

#endif