#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>
#include <cstddef>
#include <cstdint>

#include <functional>
#include <memory>

namespace limen { class Entity; typedef limen::Entity Object; namespace property { struct Table; } namespace description { struct Description; } }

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
		// it was taken by `holder`: its OnTaken, and the player's OnPlayerPickup (Source's: Portal's gun opens its chamber's door)
		void LIMEN_API taken( limen::Object& item, limen::Entity& holder );
		// a new item from a description, given to it; NULL if it made none
		limen::Object* LIMEN_API make( limen::Object& holder, const limen::stl::string& description );

		// what can be given (the spawn menu's Weapons): items by group (a game's, the engine's tools), each a description to make one of; a group
		// lists them as it is asked (an add-on's from its game's data), registered as its library opens, taken out as it closes
		struct LIMEN_API Offer { limen::stl::string group, name, file; };
		using Offers = std::function<limen::stl::vector<Offer>()>;
		void LIMEN_API offer( const limen::stl::string& group, const Offers& );
		bool LIMEN_API unoffer( const limen::stl::string& group );
		limen::stl::vector<Offer> LIMEN_API offers(); // every group's, in the order they were registered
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
		// how many of a kind it holds, its items' counts (ammo)
		uint32_t LIMEN_API count( limen::Object& holder, const limen::stl::string& kind );
		// `n` of a kind used up, its last stacks first, an item with none left gone: how many it had
		uint32_t LIMEN_API spend( limen::Object& holder, const limen::stl::string& kind, uint32_t n );
		// `n` of a kind given: onto its stacks of it, up to the most its kind's items allow (`most` when it holds none), else as an item of its own out of the
		// world, which has no model: how many it took
		uint32_t LIMEN_API add( limen::Object& holder, const limen::stl::string& kind, uint32_t n, uint32_t most = 0 );
		// its view model (in the player's hand) plays what it does (`fire`: one of its view's clips for it, else the clip of that name) and then its idle
		// (`then`; none and `held`: it stays at its end, a swing wound up); false: no view, no such clip
		bool LIMEN_API animate( limen::Object& item, const limen::stl::string& what, const limen::stl::string& then = "idle", bool held = false );
		// where its shots leave its view model (item.view.muzzle), in the world where the eye sees it (its view's narrower lens carried over), and
		// `scale` how much larger than the world's that lens draws there; false: no view, no muzzle
		bool LIMEN_API muzzle( limen::Object& item, pod::Vector3f& at, float* scale = NULL );
		// likewise a place on its view model: a node of its model and a place from it; false: no view, no such node
		bool LIMEN_API onView( limen::Object& item, const limen::stl::string& node, const pod::Vector3f& offset, pod::Vector3f& at, float* scale = NULL );
		// its view's glows flare (item.view.glows' `flare`: a cleanser closing a portal gun's portals)
		void LIMEN_API flare( limen::Object& item );
		// what its view loads its model with (its prefab, the model, the view's field of view; `fov` <= 0: its own, else 90): an export makes the model so;
		// null: it has no view model
		// one of an item's sounds, found as its own description names it (a Dark gun's `tags:` in its game's schemas, which it carries), heard from its
		// holder; else found from the holder; the file, "" none
		limen::stl::string LIMEN_API sound( limen::Object& item, limen::Entity& holder, const limen::stl::string& ref );
		// what it started with (its description's `inventory.items`) made again, as for a holder that came back from its death holding nothing; false: it holds something, or has no inventory
		bool LIMEN_API restock( limen::Object& holder );
		std::shared_ptr<const limen::description::Description> LIMEN_API viewOf( limen::Object& item, float fov = 0.0f );
		// what holds it, NULL none
		limen::Object* LIMEN_API holderOf( limen::Object& item );
		// the player in control: its attack and attack2 are what its hand holds
		bool LIMEN_API controls( limen::Object& holder );
		// one of it used by its holder (its `item.use`: a hypo's health, a battery's charge): it is one less; false: nothing it does is wanted, kept
		bool LIMEN_API use( limen::Object& holder, limen::Object& item );
		// its name as shown, and with its count when more than one
		limen::stl::string LIMEN_API nameOf( limen::Object& item );
	}
}
