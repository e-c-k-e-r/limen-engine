#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/property/property.h>

namespace limen {
	// the player's hurt, death and return: a hurt flashes its view its colour, more for more of its health taken (Half-Life 2's damage flash), and
	// unhurt a while it heals (Portal's); its body (its PlayerModelBehavior's) falls as a ragdoll from where it stood and the eye follows it from
	// behind and above, or with no body the eye drops to the floor; an attack or a jump once `delay` is over brings it back where it came in (where it
	// first stood), whole, with what it started with if it holds nothing (Garry's Mod's)
	namespace PlayerLifeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool respawn = true; // an attack or a jump brings it back
			float delay = 1.0f; // seconds dead before one does
			float distance = 2.0f; // how far behind its body the eye follows it, metres
			float height = 0.8f; // how far above
			struct {
				pod::Vector4f color = { 0.8f, 0.0f, 0.0f, 0.6f }; // its flash: its colour, and how much it covers for a hurt of its whole health
				float least = 0.15f; // the least share of that a hurt covers
				float seconds = 0.4f; // to clear
			} hurt;
			struct {
				float wait = -1.0f; // seconds unhurt before it heals; below 0 never
				float rate = 0.0f; // health a second
			} heal;

			// runtime state, not properties
			struct {
				float health = -1.0f; // as it was last tick (below 0: not yet seen)
				double hurt = 0.0; // when it was last hurt
				float healed = 0.0f; // health owed from its healing, short of a whole point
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
	// a map's rules for its player: what its description says of a player's life and health (life.heal, life.hurt, health.takes...), its movement
	// (movement.*), its head's bob (camera.bob.*) and its gravity (physics.gravity) given to the player that comes in (Portal's: it heals, it takes
	// half of a hurt, its fixed skill's; each game's way of moving)
	namespace PlayerRulesBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			// runtime state, not properties
			struct { size_t given = 0; } run; // the player it gave them to
		);
	}
}
