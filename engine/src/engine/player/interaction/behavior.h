#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace PlayerInteractionBehavior {
		// entity:Use.%UID%, to what is used and to its user: who uses it, what (by uid, 0 none) and how far into it the use reached (-1 nothing)
		struct Use {
			size_t user = 0, uid = 0;
			float depth = -1;
			static const limen::property::Table& properties();
		};
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float length = 4.0f; // (metres)
			bool useHeld = false; // its use down at the last tick: a use is a press, one held is not used again

			static const limen::property::Table& properties();
		);
	}
}