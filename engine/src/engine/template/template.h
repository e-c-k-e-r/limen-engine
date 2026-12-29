#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/ext/json/json.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// what a template makes: descriptions of entities placed about it, made again by I/O where it is or where a maker is, each a spawn a save keeps;
// the map's own entities it was made from taken out as the scene starts unless kept; names kept, or each making's own when they link to each other;
// each under the one its parent names as it is made, where it is (Source's point_template, SpawnHierarchicalList). A maker makes a template's entities at its own place, sent off at a speed (Source's env_entity_maker)
namespace limen {
	namespace TemplateBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<ext::json::Value> entities; // descriptions, each transform in its own space
			limen::stl::vector<limen::stl::string> parents; // by entity: the name of what it goes under as it is made, one of its own or another; "" none
			limen::stl::vector<limen::stl::string> originals; // the map's entities it was made from, by name: taken out as it starts
			bool keep = false; // the originals stay
			bool names = false; // names as described, else a making's own (name&0001) when they link to each other

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// its entities made placed about `at` (world) as they are about it; what was made
		limen::stl::vector<limen::Object*> LIMEN_API make( limen::Object& self, const pod::Transform<>& at );
	}
	// what it sends off: a description made at its place, along its +z at `speed`, `count` at once as it starts, another `respawn` seconds after one
	// explodes, while it is on (Source's point_combine_ball_launcher, Portal's point_energy_ball_launcher); each given these properties
	namespace LauncherBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string what; // a description
			float speed = 0.0f; // m/s
			uint32_t count = 1; // as it starts on
			float respawn = 4.0f; // seconds; less than 0 none
			bool on = true;
			ext::json::Value given; // properties set on each, by name (an energy ball's life)
			limen::stl::string sound; // as one is sent off
			float every = 0.0f; // seconds between those it starts with (an emitter's: System Shock 2's goo egg spits four, a tenth of a second apart)
			limen::stl::vector<limen::stl::string> more; // descriptions let out where it is with each it sends off (at rest: the goo egg's cloud)

			// runtime state, not properties
			struct {
				limen::stl::vector<double> due; // when the next are sent off (while it is off: how long from when it is on)
				bool started = false;
				// what it sent off that is still out (uids), and which of them it hears go off (a hook: a save's load brings them back without)
				limen::stl::vector<size_t> out;
				limen::stl::vector<size_t> heard;
				size_t owner = 0; // whose what it sends off is (spared its contact): the one that let it out, else itself
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// one sent off now; what was made
		limen::Object* LIMEN_API launch( limen::Object& );
	}
	// a place a maker makes at (Source's info_npc_spawn_destination): not again for `reuse` s; what is made here named `rename` (none: as it is);
	// OnEntitySpawned as one is (it the activator)
	namespace SpawnPlaceBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float reuse = 1.0f;
			limen::stl::string rename = "";

			// runtime state, not properties
			struct { double next = -1.0; } run; // when it may be made at again
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	namespace MakerBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string from = ""; // the template, by name; none: its own (a template on itself)
			pod::Vector3f velocity = {}; // what it makes is sent off at, in its own space, m/s
			float spread = 0.0f; // and as far off it at random, 0 to 1
			// how many it makes in all (0: no end), how many of them alive at once (0: any), seconds between its makings while it is on (0: as soon
			// as its counts allow; less than 0: only as it is told, Spawn or ForceSpawn); Source's npc_template_maker's MaxNPCCount,
			// MaxLiveChildren, SpawnFrequency
			uint32_t count = 0, alive = 0;
			float every = -1.0f;
			bool on = true;
			// where it makes: at one of its `places` (by name, limen::SpawnPlaceBehavior; none: where it is) free and ready, where the player sees
			// it or does not (`sight`: "seen", "unseen", "any"), the nearest or farthest from the player or any (`choose`), Source's
			// DestinationGroup and its criteria; `hidden`: none made while the player sees where it makes (Source's flag 128)
			limen::stl::string places = "", sight = "any", choose = "any";
			bool hidden = false;

			// runtime state, not properties
			struct {
				limen::stl::vector<size_t> made; // what it made that lives (the first of each making)
				uint32_t spawned = 0;
				double next = -1.0;
				bool told = false; // all it made dead, told (OnAllSpawnedDead)
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
