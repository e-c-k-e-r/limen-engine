#pragma once

#include <limen/config.h>
#include <cstddef>
#include <cstdint>

namespace limen { class Entity; typedef limen::Entity Object; }

// damage: health taken from what has some (a HealthBehavior), by a trigger's hurt, a pusher's block, a weapon
namespace limen {
	namespace damage {
		// its kinds, bits (Source's damagetype)
		enum Kind : uint32_t { GENERIC = 0, CRUSH = 1 << 0, BULLET = 1 << 1, SLASH = 1 << 2, BURN = 1 << 3, FALL = 1 << 5, BLAST = 1 << 6, CLUB = 1 << 7, SHOCK = 1 << 8 };
		// `amount` taken from it (less than 0: given, up to its most), by `inflictor` (what did it) for `attacker` (whose it is; uids, 0 none): true where it
		// took it (it has health, and is not dead)
		bool LIMEN_API apply( limen::Entity& target, float amount, uint32_t kind = GENERIC, size_t inflictor = 0, size_t attacker = 0 );
		// `amount` given to each that moves and that its body touches (what is in a pusher's way): how many took it
		size_t LIMEN_API contacts( limen::Object& self, float amount, uint32_t kind = CRUSH );
	}
}
