#pragma once

#include <limen/config.h>
#include <cstddef>
#include <cstdint>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/string.h>

namespace limen { class Entity; typedef limen::Entity Object; }

// damage: health taken from what has some (a HealthBehavior), by a trigger's hurt, a pusher's block, a weapon
namespace limen {
	namespace damage {
		// its kinds, bits (Source's damagetype where it has one; then System Shock 2's stimuli it lacks: pierce its armour-piercing rounds, emp, cold,
		// psi, and toxin and acid its worms' anti-human and anti-annelid)
		enum Kind : uint32_t { GENERIC = 0, CRUSH = 1 << 0, BULLET = 1 << 1, SLASH = 1 << 2, BURN = 1 << 3, FALL = 1 << 5, BLAST = 1 << 6, CLUB = 1 << 7, SHOCK = 1 << 8,
			ENERGY = 1 << 10, POISON = 1 << 17, RADIATION = 1 << 18, ACID = 1 << 20, DISSOLVE = 1 << 26, PIERCE = 1 << 27, EMP = 1 << 28, COLD = 1 << 29, PSI = 1 << 30 };
		// a kind by its name (bullet, blast, emp, ...; lower case), 0 none; a kind's name ("" none or more than one)
		uint32_t LIMEN_API kindNamed( const limen::stl::string& );
		limen::stl::string LIMEN_API nameOf( uint32_t kind );
		// `amount` taken from it (less than 0: given, up to its most), by `inflictor` (what did it) for `attacker` (whose it is; uids, 0 none): true where it
		// took it (it has health, and is not dead)
		bool LIMEN_API apply( limen::Entity& target, float amount, uint32_t kind = GENERIC, size_t inflictor = 0, size_t attacker = 0 );
		// `amount` given to each that moves and that its body touches (what is in a pusher's way): how many took it
		size_t LIMEN_API contacts( limen::Object& self, float amount, uint32_t kind = CRUSH );
		// an explosion's (Source's RadiusDamage): `amount` at `center`, less with distance to none at `radius` (metres), given to what has health and that it
		// sees (none behind what blocks), and what moves pushed away by as much (Source's explosive force, at most a 75 kg body's 400 units a second); `spared`'s
		// entity neither: how many took it
		size_t LIMEN_API radius( const pod::Vector3f& center, float radius, float amount, uint32_t kind = BLAST, size_t inflictor = 0, size_t attacker = 0, const limen::Entity* spared = NULL );
		// what pushes a body hit by `amount` (Source's, a 75 kg body's 4 units a second for each, at most `most`'s), N s
		float LIMEN_API push( float amount, float most = 400.0f );
	}
}
