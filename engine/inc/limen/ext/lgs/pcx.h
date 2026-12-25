#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		bool LIMEN_API loadPalette( const limen::stl::string& family, limen::stl::vector<uint8_t>& palette );
		bool LIMEN_API loadPcx( pod::Image& image, const limen::stl::vector<uint8_t>& buffer, const uint8_t* paletteData = NULL );
		// a bitmap animation's frames as the image's layers (`name_.pcx`: name_00.pcx, name_01.pcx...); false none
		bool LIMEN_API loadFrames( pod::Image& image, const limen::stl::string& filename );
		// how many frames it has and the first's size in pixels, without reading them; false none
		bool LIMEN_API frameInfo( const limen::stl::string& filename, size_t& frames, pod::Vector2ui& size );
	}
}
#endif