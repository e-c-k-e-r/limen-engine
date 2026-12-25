#pragma once

#include <limen/config.h>

namespace ext {
	namespace valve {
		// Source light falloff as VRAD makes it: 1 / (constant + linear * d + quadratic * d^2), d in Source units, min 1
		struct LightFalloff {
			float constant = 0.0f, linear = 0.0f, quadratic = 1.0f;
			float scale = 1.0f;
			bool keyed = false;
		};
		// from the entity's keys: `constant`, `linear`, `quadratic`, `fifty`, `zero`
		LightFalloff lightFalloff( float constant, float linear, float quadratic, float fifty, float zero );
		float lightRange( const LightFalloff& falloff, float cutoff, float limit );
	}
}
