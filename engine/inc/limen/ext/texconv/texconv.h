#pragma once

#include <limen/config.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <limen/utils/image/image.h>
#include <limen/utils/renderer/enums.h>
#include <algorithm>

namespace pod {
	struct TextureOptions {
		limen::stl::string format = "ARGB1555";
		bool mipmap = false;
		bool compress = false;
		bool stride = false;
		bool nearest = false;
		bool bilinear = false;
		bool verbose = false;

		limen::stl::string input;
		limen::stl::string output;

		limen::stl::string previewFile;
		limen::stl::string codeUsageFile;
	};

	// in case palette data needs to be saved
	struct Dtex {
		limen::stl::vector<uint8_t> imageData;
		limen::stl::vector<uint8_t> paletteData;
	};
}

namespace ext {
	namespace texconv {
		// what the Dreamcast gets of an image, the one rule (the cache's conversion of a file, an export's, a bake's, what the PVR draws of one that has
		// none): a lightmap (RGBE) 128 x 128, tonemapped as it is drawn, RGB565; anything else 64 x 64, RGB565 when it is opaque, else ARGB4444,
		// VQ-compressed; never bigger than it is, nor smaller than 8 x 8 (what texconv takes)
		inline pod::Vector2ui dreamcastSize( const pod::Image& image, bool lightmap ) {
			const uint32_t most = lightmap ? 128 : 64;
			const auto& size = image.size;
			return { std::max<uint32_t>( 8, std::min<uint32_t>( most, size.x ) ), std::max<uint32_t>( 8, std::min<uint32_t>( most, size.y ) ) };
		}
		inline bool lightmapOf( const pod::Image& image, const limen::stl::string& name ) { return name.rfind( "lightmap", 0 ) == 0 || image.format == limen::renderer::enums::Format::R8G8B8A8_RGBE; }
		limen::stl::string LIMEN_API dreamcastFormat( const pod::Image& image, bool lightmap );
		pod::Dtex LIMEN_API dreamcast( const pod::Image& image, bool lightmap );

		// reads from memory (compress: -1 per the format, "auto" compressed)
		pod::Dtex LIMEN_API convert( const pod::Image& image, const limen::stl::string& format = "auto", int compress = -1 );
		// reads from disk
		inline pod::Dtex LIMEN_API convert( const limen::stl::string& input, const limen::stl::string& format = "auto" ) {
			pod::Image image;
			limen::image::open( image, input );
			return convert( image, format );
		}
		// CLI-like
		bool LIMEN_API convert( const pod::TextureOptions& opts );

		// dumps to disk
		bool LIMEN_API save( const pod::Dtex&, const limen::stl::string&, bool = false );
		// dumps to buffer
		bool LIMEN_API save( const pod::Dtex&, limen::stl::vector<uint8_t>& );
	}
}