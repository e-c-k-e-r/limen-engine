#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/property/property.h>

namespace limen {
	// the player's death and its return: its body (its PlayerModelBehavior's) falls as a ragdoll from where it stood and the eye follows it from behind
	// and above, or with no body the eye drops to the floor; an attack or a jump once `delay` is over brings it back where it came in (where it first
	// stood), whole, with what it started with if it holds nothing (Garry's Mod's)
	namespace PlayerLifeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool respawn = true; // an attack or a jump brings it back
			float delay = 1.0f; // seconds dead before one does
			float distance = 2.0f; // how far behind its body the eye follows it, metres
			float height = 0.8f; // how far above

			// runtime state, not properties
			struct {
				bool dead = false;
				bool down = true; // an attack or a jump down (one held through its death is no press)
				double since = 0.0;
				bool placed = false; // where it came in is known
				pod::Transform<> spawn; // where it came in, world space
				pod::Transform<> eye; // its eye as it died, given back
				size_t body = 0; // its body's entity while it lies, 0 none
				pod::Transform<> bodyAt; // its body's own transform as it died (under the player's), given back
				uint32_t category = 0; // what it collided as
				int32_t held = -1; // what it held in hand, put away as it died
				pod::Vector3f look = { 0, 0, 1 }; // which way it faced, level
				float yaw = 0.0f, pitch = 0.0f; // the eye's way about its body, turned by the mouse (a pitch about +x looks down)
			} run;
			static const limen::property::Table& properties();
		);
	}
}
