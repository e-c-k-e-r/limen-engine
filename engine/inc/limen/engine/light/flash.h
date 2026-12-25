#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>

namespace limen { class Entity; typedef limen::Entity Object; }

namespace limen {
	namespace light {
		// a point light that fades out over `seconds` and is gone (a muzzle's, an explosion's: Source's dlights): no shadow, not baked; in the current
		// scene; NULL none made
		limen::Object* LIMEN_API flash( const pod::Vector3f& at, const pod::Vector3f& color, float power, float range, float seconds );
	}
}
