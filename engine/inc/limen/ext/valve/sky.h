#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>

namespace ext {
	namespace valve {
		struct LIMEN_API SkyFace {
			const uint8_t* pixels = NULL; // RGBA, 8 bits each
			uint32_t width = 0, height = 0;
		};
		// which face (index in `ft bk lf rt up dn`) a direction falls on and where, s and t from -1 to 1
		// direction is in engine axes (x right, y up, z forward), not source's
		size_t LIMEN_API skyFaceOf( const pod::Vector3f& direction, float& s, float& t );
		// the six faces as a cube map layers (+x -x +y -y +z -z), false if a face has no pixels
		bool LIMEN_API skyToCube( const SkyFace faces[6], uint32_t size, limen::stl::vector<uint8_t>& pixels );
		// gmod `painted` sky as a cube map: gradient bottom to top, disc of `sun`
		void LIMEN_API skyNarrow( const uint16_t* rgba, size_t texels, limen::stl::vector<uint8_t>& pixels );
		void LIMEN_API skyPaint( uint32_t size, const pod::Vector3f& top, const pod::Vector3f& bottom, float fadeBias, const pod::Vector3f& sunDirection, float sunSize, const pod::Vector3f& sun, limen::stl::vector<uint8_t>& pixels );
	}
}
