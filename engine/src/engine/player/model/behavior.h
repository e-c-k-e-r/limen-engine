#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace PlayerModelBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool hide = true;
			bool track = true;
			bool set = false;
			bool hidden = false; // as it was last set: `hide`, unless the editor's eye looks at it
			pod::Vector3f scale = {1,1,1};

			pod::Transform<>* reference = NULL;

			static const limen::property::Table& properties();
		);
	}
}