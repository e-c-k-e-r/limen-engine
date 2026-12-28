#pragma once

#include <limen/config.h>
#if LIMEN_USE_TRUETYPE
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>
#include <limen/ext/truetype/truetype.h>
#include <limen/utils/image/atlas.h>
#include <limen/utils/mesh/mesh.h>

namespace pod {
	struct Glyph {
		pod::Vector2ui size = {};
		pod::Vector2i bearing = {};
		pod::Vector2i advance = {};
		pod::Vector2i padding = {};
		size_t spread = 0;
		bool sharp = false; // rasterized (no signed distances) unsmoothed: fine marks kept whole at small sizes

		limen::stl::vector<uint8_t> buffer;
	};
}

namespace limen {
	namespace glyph {
		ext::truetype::Font LIMEN_API initialize( const limen::stl::string& font );
		uint8_t* LIMEN_API generate( pod::Glyph& glyph, ext::truetype::Font& face, uint64_t c, size_t size = 48 );
		uint8_t* LIMEN_API generate( pod::Glyph& glyph, ext::truetype::Font& face, const limen::stl::string& s, size_t size = 48 );
		uint8_t* LIMEN_API generate( pod::Glyph& glyph, ext::truetype::Font& face );

		void LIMEN_API generateSdf( pod::Glyph& glyph );
	}
}

#endif