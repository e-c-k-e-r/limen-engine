#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>

namespace limen {
	namespace procgen {
		struct LIMEN_API Sky {
			pod::Vector3f top = {}, bottom = {};
			pod::Vector3f sun = {}, moon = {};
			pod::Vector3f sunColour = {}, moonColour = {};
			float sunPower = 0.0f, moonPower = 0.0f; // the light of each, 0 under the horizon
			pod::Vector3f ambient = {}; // the light that comes from all about
		};
		constexpr uint32_t SKY_SIZE = 256;
		Sky LIMEN_API skyAt( float hour );
		// cube map of `size`, 6 layers of RGBA8: gradient, horizon glow, sun and moon, night stars
		void LIMEN_API paintSky( uint32_t size, const Sky& sky, limen::stl::vector<uint8_t>& pixels );
		// direction of a cube map layer texel (in -1 to 1), not unit
		pod::Vector3f LIMEN_API skyDirection( size_t layer, float s, float t );
	}
}
