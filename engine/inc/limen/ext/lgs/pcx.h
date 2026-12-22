#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		bool LIMEN_API loadPalette( const limen::stl::string& family, limen::stl::vector<uint8_t>& palette );
		bool LIMEN_API loadPcx( pod::Image& image, const limen::stl::vector<uint8_t>& buffer, const uint8_t* paletteData = NULL );
	}
}
#endif