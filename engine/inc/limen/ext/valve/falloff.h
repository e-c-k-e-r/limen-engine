#pragma once

#include <limen/config.h>

namespace ext {
	namespace valve {
		// Source light falloff as VRAD makes it: 1 / (constant + linear * d + quadratic * d^2), d in Source units, min 1
		struct LIMEN_API LightFalloff {
			float constant = 0.0f, linear = 0.0f, quadratic = 1.0f;
			float scale = 1.0f;
			bool keyed = false;
		};
		// from the entity's keys: `constant`, `linear`, `quadratic`, `fifty`, `zero`
		LightFalloff LIMEN_API lightFalloff( float constant, float linear, float quadratic, float fifty, float zero );
		float LIMEN_API lightRange( const LightFalloff& falloff, float cutoff, float limit );
	}
}
