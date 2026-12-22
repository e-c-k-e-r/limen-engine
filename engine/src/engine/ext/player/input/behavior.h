#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace PlayerInputBehavior {
		// system:Control.%UID%: the player in control or not; auto, the other
		struct Control {
			uf::property::Toggle control = uf::property::Toggle::AUTO;
			static const uf::property::Table& properties();
		};
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector2f movement = {};
			pod::Vector2f look = {};

			bool control = true;
			uf::stl::string menu = "";

			bool jump = false;
			bool crouch = false;
			bool run = false;
			bool walk = false;
			bool use = false;
			bool noclipToggle = false;
			bool menuToggle = false; // its key pressed this frame
			bool menuHeld = false; // its key down (seen out of control too)

			float magnitude = 1.0f;
		);
	};
}