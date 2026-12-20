#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace DaySkyBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// sky of a generated world through the town's day, repainted for the hour
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				uf::stl::string sun = "Sun";
				float step = 1.0f, fineStep = 0.1f;
				bool fine = false;
				bool ambient = true;
			} settings;
			int64_t stepped = -1;
			float hour = 0.0f; // the hour that it was painted for

			static const uf::property::Table& properties();
		);
	}
}
