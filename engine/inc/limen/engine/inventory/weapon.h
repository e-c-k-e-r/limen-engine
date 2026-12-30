#pragma once

#include <limen/config.h>
#include <cstddef>
#include <cstdint>

namespace limen { class Entity; typedef limen::Entity Object; }

// weapons (a WeaponBehavior's items): what shoots, strikes or throws while in its holder's hand; the player's attack and attack2 pull its triggers,
// reload fills its clip from what ammo the player carries (items of its kind)
namespace limen {
	namespace weapon {
		enum Trigger : uint32_t { PRIMARY = 0, SECONDARY = 1 };
		// its trigger held or let go, as its holder's own (an AI's): it fires as its rate, its clip and its holder's ammo let it
		void LIMEN_API trigger( limen::Object& weapon, uint32_t which, bool down );
		// its clip filled from its holder's ammo: false when full, with none to fill it, or busy
		bool LIMEN_API reload( limen::Object& weapon );
		// rounds in a trigger's clip, -1 it has none
		int32_t LIMEN_API clip( limen::Object& weapon, uint32_t which = PRIMARY );
		// what its holder carries of a trigger's ammo
		uint32_t LIMEN_API ammo( limen::Object& weapon, uint32_t which = PRIMARY );
		// it is one
		bool LIMEN_API is( limen::Object& weapon );
		// its first clip's ammo switched to the next of its kinds its holder has (its alternates: AP rounds), the rounds in it given back: false none
		bool LIMEN_API switchAmmo( limen::Object& weapon );
		// the kind of ammo a trigger fires now
		limen::stl::string LIMEN_API ammoKind( limen::Object& weapon, uint32_t which = PRIMARY );
		// a charged one (a clip that no ammo fills: an energy gun's) filled by `share` of its clip (1: full): false none to fill
		bool LIMEN_API charge( limen::Object& weapon, float share = 1.0f );
		// how full its charge is, 0 to 1; -1 it has none
		float LIMEN_API charged( limen::Object& weapon );
		// which trigger fired last, 1 or 2 (Portal's gun's light: the last portal's colour); 0 none yet, or not a weapon
		uint32_t LIMEN_API last( limen::Object& weapon );
		// a trigger places portals; and its portal would be put where its holder aims now (its quick info's brackets)
		bool LIMEN_API portal( limen::Object& weapon, uint32_t which = PRIMARY );
		bool LIMEN_API placeable( limen::Object& weapon, uint32_t which = PRIMARY );
	}
}
