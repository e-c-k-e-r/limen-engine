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
	}
}
