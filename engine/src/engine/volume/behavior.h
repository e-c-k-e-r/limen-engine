#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/unordered_map.h>

#include <functional>

namespace limen { namespace record { class Writer; class Reader; } }

// volumes, filters, their effects, and health; Source's trigger_* and filter_*, Dark's tripwires and traps; importers map game keys onto these
// a Trigger tracks who is inside and ticks only while occupied, woken by a touch; its effects are behaviors on its entity, told of arrivals and departures
// and run while it is awake
namespace limen {
	// arrivals and departures per `who` and filter; OnTrigger at the first and every `wait` while occupied; Dark's on and off signals along its links
	// once: nothing after its first OnTrigger
	namespace TriggerBehavior {
		enum Who : uint32_t { PLAYERS = 1, NPCS = 2, PHYSICS = 8, ALL = 64 };
		enum class Signal : uint8_t { ON, OFF, NONE };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool enabled = true;
			uint32_t who = PLAYERS; // flags: players 1, npcs 2, physics 8 for bodies with mass, all 64
			limen::stl::string filter; // a Filter's name
			float wait = 0.2f; // seconds between OnTriggers while touched
			bool once = false;
			Signal enter = Signal::ON, exit = Signal::NONE;
			bool mono = false; // signals only on the first arrival and the last departure
			bool invert = false;
			// set off by a look: OnTrigger only once one in it has looked at `target`'s middle (within the cone whose cosine is `cone`) for `time` seconds
			// on end, else OnTimeout `timeout` seconds after it came in (0: never), not OnTrigger until it has left (Source's trigger_look)
			struct { limen::stl::string target; float cone = 0.0f, time = 0.0f, timeout = 0.0f; } look;

			// runtime state, not properties
			struct {
				limen::stl::vector<size_t> touching; // uids in arrival order
				double next = -1.0; // earliest next OnTrigger, I/O clock
				bool spent = false;
				struct { double since = -1.0, looking = -1.0; bool timedOut = false; } look; // its first's arrival, when its look began (-1: not looking)
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// `inside`: uids now; `through`: those that entered and left since the last update; fires arrivals, departures, outputs, signals and effects
		void update( limen::Object&, const limen::stl::vector<size_t>& inside, const limen::stl::vector<size_t>& through = {} );
		// body kind per `who`, then its filter
		bool takes( limen::Object&, limen::Entity& other );
		// everyone leaves, outputs and effects told, as on disable
		void empty( limen::Object& );
		// empty when not a trigger
		const limen::stl::vector<size_t>& touching( limen::Object& );
		// its body's collision mask for `who`
		uint32_t maskOf( uint32_t who );
	}

	// passes by name, class, or other filters, all or any; negatable; with none set, passes everything
	namespace FilterBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<limen::stl::string> names; // case-insensitive, a trailing * is a wildcard
			limen::stl::vector<limen::stl::string> classes;
			limen::stl::vector<limen::stl::string> members; // other filters, by name
			bool any = false; // one member passing is enough
			bool negate = false;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		bool passes( limen::Object& filter, limen::Entity& other, size_t depth = 0 );
		// the named Filter as `from` resolves it; no such filter passes everything
		bool passes( limen::Entity& from, const limen::stl::string& name, limen::Entity& other );
	}

	// takes damage from limen::damage::apply and heals; dead at 0; one starting with none cannot be hurt
	namespace HealthBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float health = 0.0f;
			float max = 0.0f; // 0: its initial health
			float armor = 0.0f; // takes most of the damage while it lasts (Source's suit: 80%, point for point; not a fall's)
			float armorMax = 0.0f; // the most armour it holds; 0 none
			// how much of each kind of damage it takes, by the kind's name (limen::damage::kindNamed: emp 4, blast 0.5); a hurt of several kinds takes
			// each's; kinds not here whole (System Shock 2's vulnerabilities)
			limen::stl::unordered_map<limen::stl::string, float> takes;
			// its death: a clip played once on its skin, held at its end; whether its body stays in the way (not: nothing hits it, it stays where it fell)
			struct {
				limen::stl::string animation;
				bool solid = true;
				bool ragdoll = false; // its model falls as a ragdoll of its bones' bodies from where it stood (Half-Life 2's characters)
				bool corpse = false; // its clip played, its body a box of its bones where they lie: met, pushed, carried as a prop (System Shock 2's creatures)
				limen::stl::string sound; // what it sounds as it dies, played on it (a camera's: System Shock 2's camdie)
				pod::Vector4f flash = { 0, 0, 0, 0 }; // a flash of this colour where it is as it dies (a camera's sparks); none (alpha 0) none
			} death;
			// what a hit on it shows (Source's blood colour): a puff of its colour where it is struck and a splat on what is behind it; none (alpha 0) a
			// thing that does not bleed (a robot, a turret)
			pod::Vector4f blood = { 0, 0, 0, 0 };

			struct {
				bool dead = false;
				bool laid = false; // its death is shown: played, its body out of the way
				uint32_t category = 0; // what its body collided as before its death put it out of the way; 0 untouched
				bool froze = false; // its death froze its body
				std::function<void( limen::Object&, size_t )> died; // with the killer; its Breakable listens
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// negative heals up to max; inflictor and attacker are uids; false when there is nothing to take or give
		bool hurt( limen::Object&, float amount, uint32_t kind = 0, size_t inflictor = 0, size_t attacker = 0 );
		// fires its outputs; dies at 0
		void set( limen::Object&, float health, size_t activator = 0 );
		// alive again with `health` (0: its most), what its death did to its body undone (health:Revived)
		void revive( limen::Object&, float health = 0.0f );
	}

	// gives health or armour, a point at a time, to one that holds a use on it (looking at it, near), from what it has left: Source's item_healthcharger and
	// item_suitcharger
	namespace ChargerBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float health = 0.0f; // what it has left to give of health
			float armor = 0.0f; // of armour
			float rate = 10.0f; // points a second
			float reach = 2.0f; // metres from the user's eye, still using it
			bool weapons = false; // a use fills its user's charged weapons at once, as often as it is used (System Shock 2's recharging station)
			struct { limen::stl::string start, loop, deny; } sounds;

			// runtime state, not properties
			struct {
				size_t user = 0; // being given to, 0 none
				float owed = 0.0f; // of a point, between ticks
				float most = 0.0f; // what it started with: its share left is said by it
				limen::stl::string playing; // its loop's file, while charging
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	// Source's trigger_hurt: `damage` a second, applied each half second to those inside; one leaving before its first hit is hurt on the way out
	namespace HurtBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float damage = 10.0f; // health a second, negative heals
			float cap = 0.0f; // Source's damagecap; its doubling is not implemented
			uint32_t kind = 0; // limen::damage kinds, Source's damagetype bits

			struct {
				double next = -1.0;
				limen::stl::vector<size_t> hurt; // hurt last time
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		void during( limen::Object& );
		void left( limen::Object&, size_t uid );
	}

	// those inside move along `direction`, in its own space, at `speed` at least
	namespace PushBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector3f direction = { 0, 1, 0 };
			float speed = 2.54f; // metres a second

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// raises the velocity's component along the unit `way` to at least `speed`
		pod::Vector3f pushed( const pod::Vector3f& velocity, const pod::Vector3f& way, float speed );
		void during( limen::Object& );
	}

	// those inside fall by their own gravity times `scale`, 0 weightless, restored on leaving; with keep, the world's times `scale`, kept after leaving
	namespace GravityBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float scale = 1.0f;
			bool keep = false; // Source's trigger_gravity

			struct { limen::stl::unordered_map<size_t, pod::Vector3f> had; } run; // gravity on entering, by uid
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		void entered( limen::Object&, size_t uid );
		void left( limen::Object&, size_t uid );
	}

	// moves a subject to its destination target, else to itself, facing the destination's way; with a landmark, keeps its offset from it
	// subjects: those entering its trigger, or on input the activator, the player, or its signal links' targets, Dark's TrapTeleport
	namespace TeleportBehavior {
		enum class Who : uint8_t { TOUCHERS, ACTIVATOR, PLAYER, LINKED };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string destination;
			limen::stl::string landmark;
			Who who = Who::TOUCHERS;
			bool orient = true; // faces as its destination does

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// false: nowhere to go
		bool teleport( limen::Object&, limen::Entity& subject, const limen::stl::string& destination = "" );
		void entered( limen::Object&, size_t uid );
	}

	// a level change: to its map (a name alone: beside the one loaded), the player carried over by its landmark (limen::save::travel), as the player
	// comes into its trigger (where `touch`) or by ChangeLevel (Source's trigger_changelevel; Dark's mission's end)
	namespace LevelChangeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string map;
			limen::stl::string landmark;
			limen::stl::string landmarkKind; // of those named as its landmark, the one of this class (Source's info_landmark); none: the first
			bool touch = true;

			// runtime state, not properties: it went (once); the player was put inside it arriving, and has not left it yet
			struct { bool gone = false, waiting = false; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		bool change( limen::Object& ); // false: it went already, or could not
		void entered( limen::Object&, size_t uid );
		void left( limen::Object&, size_t uid );
	}

	// removes from the world, on input, its targets or its signal links' targets as Dark's traps do; else those entering its trigger
	// only bodies with mass when `dynamic`; never the player unless `player`
	namespace RemoveBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string targets;
			bool linked = false;
			bool dynamic = true;
			bool player = false;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		bool removes( limen::Object&, limen::Entity& other );
		void entered( limen::Object&, size_t uid );
	}
}
