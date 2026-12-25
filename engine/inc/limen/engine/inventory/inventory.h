#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <cstddef>
#include <cstdint>

namespace limen { class Entity; typedef limen::Entity Object; namespace property { struct Table; } }

// what an entity holds (an InventoryBehavior's): items, entities with an ItemBehavior, stowed out of the world (hidden, bodiless, not ticking) until
// they are dropped or given on; one with a slot may be in hand, thawed to tick (its scripts are what it does) but still out of the world.
// A Dark container's or AI's `Contains`, a chest, a body's loot, the player's weapons and tools
namespace limen {
	namespace inventory {
		// inventory:Changed.%UID%, the holder's: what it holds or has in hand changed
		struct LIMEN_API Changed {
			size_t holder = 0, item = 0; // the item that came, went or was taken in hand, 0 none
			int32_t held = -1; // the one in hand now, by its place, -1 none
			static const limen::property::Table& properties();
		};
		// item:Equip.%UID% and item:Holster.%UID%, the item's: taken in hand by its holder, or put away
		struct LIMEN_API Hand {
			size_t holder = 0, item = 0;
			static const limen::property::Table& properties();
		};

		// takes the item in: stowed, or added to a stack of its kind that has room (it is gone then); false: no inventory, not an item, or itself
		bool LIMEN_API give( limen::Object& holder, limen::Object& item );
		// a new item from a description, given to it; NULL if it made none
		limen::Object* LIMEN_API make( limen::Object& holder, const limen::stl::string& description );
		// the item at `index` let out into the world in front of the holder, NULL none; one that `keeps` is not let go
		limen::Object* LIMEN_API drop( limen::Object& holder, int32_t index );
		// all but what it keeps, scattered where it is (its death): how many
		size_t LIMEN_API dropAll( limen::Object& holder );
		// what `from` holds given to `to` (a chest emptied by who opens it): how many
		size_t LIMEN_API transfer( limen::Object& from, limen::Object& to );
		// the item at `index` in hand, -1 none; false when that is no item to hold
		bool LIMEN_API select( limen::Object& holder, int32_t index );
		// the next item of a slot after the one in hand (its first if none of it is): false when it has none
		bool LIMEN_API selectSlot( limen::Object& holder, uint32_t slot );
		// the next (`step` > 0) or last item to hold, by slot then order
		bool LIMEN_API cycle( limen::Object& holder, int32_t step );
		int32_t LIMEN_API heldIndex( limen::Object& holder );
		limen::Object* LIMEN_API held( limen::Object& holder );
		limen::stl::vector<limen::Object*> LIMEN_API items( limen::Object& holder );
		// what holds it, NULL none
		limen::Object* LIMEN_API holderOf( limen::Object& item );
		// its name as shown, and with its count when more than one
		limen::stl::string LIMEN_API nameOf( limen::Object& item );
	}
}
