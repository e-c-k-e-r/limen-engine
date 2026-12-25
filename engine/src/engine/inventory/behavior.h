#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/inventory/inventory.h>

namespace limen { namespace record { class Writer; class Reader; } }

// items and what holds them (limen::inventory): an item is stowed while held, out of the world until let out
namespace limen {
	// something to hold: taken by a use (by one that takes), stacked with its kind, held in hand by its slot
	namespace ItemBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string name; // as shown; its entity's when empty
			uint32_t slot = 0; // 1 to 9: held in hand, chosen by that key; 0 never in hand (a key, loot)
			uint32_t count = 1; // how many it is
			uint32_t stack = 1; // most in one: one of its kind given where one has room is added to it
			limen::stl::string kind; // what stacks with it; its name when empty
			bool take = true; // a use takes it, by one that takes
			bool keep = false; // never let go (the player's tools): not dropped, not given on
			bool stowed = false; // in something from its start (Dark's contained): out of the world until what holds it takes it

			// runtime state, not properties
			struct {
				size_t holder = 0;
				bool out = false; // out of the world (its draws hidden, its body out of collisions and frozen)
				bool hand = false; // in its holder's hand: thawed
				uint32_t category = 0; // its body's collision category before it was stowed
				bool categorized = false;
				float reach = 0.0f; // how far its body reached from its middle as it was stowed (what is let out is clear of the eye by it)
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// out of the world or back in it as `run.out` says, its ticks frozen while stowed and not in hand; false while it waits on its instance or body
		bool settle( limen::Object& );
		// what it stacks with
		const limen::stl::string& kindOf( limen::Object& );
	}

	// what an entity holds: what it starts with, what it takes, what it gives (a chest), what falls where it dies
	namespace InventoryBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			// what it starts with: a description (a file: `.json`, or a uri) made for it, else a target in its scene (a name, `#id`), taken where it is
			limen::stl::vector<limen::stl::string> items;
			bool takes = false; // a use of an item takes it (the player)
			bool gives = true; // a use of it gives what it holds to the user (a chest, a body), when the user takes and it does not
			bool drops = true; // where it dies, what it holds falls
			int32_t held = -1; // which of what it starts with is in hand, by its place; -1 none

			// runtime state, not properties
			struct {
				limen::stl::vector<size_t> items; // uids, in order
				int32_t held = -1;
				limen::stl::vector<limen::stl::string> unresolved; // of `items`, still to be found or made
				bool started = false; // `items` taken in
				double since = 0.0; // when it started looking for them
				bool dropped = false; // its death's drop is done
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
