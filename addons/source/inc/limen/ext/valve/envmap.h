#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace ext {
	namespace valve {
		// source reflects `$envmap` by `$envmaptint`, a pbr material has roughness and metallic instead
		float envmapTint( const limen::stl::string& value );
		// roughness at most `roughness`, metallic at least `tint * metallicPerTint`
		struct EnvmapMaterial { float roughness = 1.0f, metallic = 0.0f; };
		EnvmapMaterial envmapMaterial( float tint, float roughness, float metallicPerTint, float currentRoughness, float currentMetallic );
	}
}
