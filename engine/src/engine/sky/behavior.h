#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace DaySkyBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// sky of a generated world through the town's day, repainted for the hour
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				limen::stl::string sun = "Sun";
				float step = 1.0f, fineStep = 0.1f;
				bool fine = false;
				bool ambient = true;
			} settings;
			int64_t stepped = -1;
			float hour = 0.0f; // hour last painted

			static const limen::property::Table& properties();
		);
	}
}
