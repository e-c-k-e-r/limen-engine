#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace PlayerInputBehavior {
		// system:Control.%UID%: the player in control or not; auto, the other
		struct Control {
			limen::property::Toggle control = limen::property::Toggle::AUTO;
			static const limen::property::Table& properties();
		};
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector2f movement = {};
			pod::Vector2f look = {};
			// a script holding the look (the physics gun turning what it holds): the frame's look goes to `taken`, which it reads and clears, not to the camera
			bool lookTaken = false;
			pod::Vector2f taken = {};
			// a script holding the wheel (the physics gun pushing and pulling what it holds): the wheel's binds (the next and last weapon) do not run
			bool wheelTaken = false;

			bool control = true;
			limen::stl::string menu = "";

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