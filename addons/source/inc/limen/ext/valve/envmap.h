#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace ext {
	namespace valve {
		// Source's envmap term: its cube map's light times `$envmaptint`, as far toward its square as `$envmapcontrast` says, whatever the surface's
		// roughness and the angle. The models' and Refract's shaders read the tint as an sRGB colour, LightmappedGeneric's as it is (linear)
		struct Envmap { float tint[3] = { 1.0f, 1.0f, 1.0f }; float contrast = 0.0f; };
		Envmap envmapOf( const limen::stl::string& shader, const limen::stl::string& tint, float contrast );
	}
}
