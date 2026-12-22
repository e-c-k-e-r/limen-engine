#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace ext {
	namespace valve {
		// source reflects `$envmap` by `$envmaptint`, a pbr material has roughness and metallic instead
		float LIMEN_API envmapTint( const limen::stl::string& value );
		// roughness at most `roughness`, metallic at least `tint * metallicPerTint`
		struct LIMEN_API EnvmapMaterial { float roughness = 1.0f, metallic = 0.0f; };
		EnvmapMaterial LIMEN_API envmapMaterial( float tint, float roughness, float metallicPerTint, float currentRoughness, float currentMetallic );
	}
}
