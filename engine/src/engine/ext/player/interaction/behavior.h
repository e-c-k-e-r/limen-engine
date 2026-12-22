#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace PlayerInteractionBehavior {
		// entity:Use.%UID%, to what is used and to its user: who uses it, what (by uid, 0 none) and how far into it the use reached (-1 nothing)
		struct Use {
			size_t user = 0, uid = 0;
			float depth = -1;
			static const uf::property::Table& properties();
		};
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float length = 4.0f; // (metres)

			static const uf::property::Table& properties();
		);
	}
}