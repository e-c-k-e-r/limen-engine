#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>

#include <functional>

namespace uf { namespace record { class Writer; class Reader; } }

// volumes, filters, their effects, and health; Source's trigger_* and filter_*, Dark's tripwires and traps; importers map game keys onto these
// a Trigger tracks who is inside and ticks only while occupied, woken by a touch; its effects are behaviors on its entity, told of arrivals and departures
// and run while it is awake
namespace ext {
	// arrivals and departures per `who` and filter; OnTrigger at the first and every `wait` while occupied; Dark's on and off signals along its links
	// once: nothing after its first OnTrigger
	namespace TriggerBehavior {
		enum Who : uint32_t { PLAYERS = 1, NPCS = 2, PHYSICS = 8, ALL = 64 };
		enum class Signal : uint8_t { ON, OFF, NONE };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			uint32_t who = PLAYERS; // flags: players 1, npcs 2, physics 8 for bodies with mass, all 64
			uf::stl::string filter; // a Filter's name
			float wait = 0.2f; // seconds between OnTriggers while touched
			bool once = false;
			Signal enter = Signal::ON, exit = Signal::NONE;
			bool mono = false; // signals only on the first arrival and the last departure
			bool invert = false;

			// runtime state, not properties
			struct {
				uf::stl::vector<size_t> touching; // uids in arrival order
				double next = -1.0; // earliest next OnTrigger, I/O clock
				bool spent = false;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// `inside`: uids now; `through`: those that entered and left since the last update; fires arrivals, departures, outputs, signals and effects
		void update( uf::Object&, const uf::stl::vector<size_t>& inside, const uf::stl::vector<size_t>& through = {} );
		// body kind per `who`, then its filter
		bool takes( uf::Object&, uf::Entity& other );
		// everyone leaves, outputs and effects told, as on disable
		void empty( uf::Object& );
		// empty when not a trigger
		const uf::stl::vector<size_t>& touching( uf::Object& );
		// its body's collision mask for `who`
		uint32_t maskOf( uint32_t who );
	}

	// passes by name, class, or other filters, all or any; negatable; with none set, passes everything
	namespace FilterBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<uf::stl::string> names; // case-insensitive, a trailing * is a wildcard
			uf::stl::vector<uf::stl::string> classes;
			uf::stl::vector<uf::stl::string> members; // other filters, by name
			bool any = false; // one member passing is enough
			bool negate = false;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		bool passes( uf::Object& filter, uf::Entity& other, size_t depth = 0 );
		// the named Filter as `from` resolves it; no such filter passes everything
		bool passes( uf::Entity& from, const uf::stl::string& name, uf::Entity& other );
	}

	// takes damage from uf::damage::apply and heals; dead at 0; one starting with none cannot be hurt
	namespace HealthBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float health = 0.0f;
			float max = 0.0f; // 0: its initial health

			struct {
				bool dead = false;
				std::function<void( uf::Object&, size_t )> died; // with the killer; its Breakable listens
			} run;
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// negative heals up to max; inflictor and attacker are uids; false when there is nothing to take or give
		bool hurt( uf::Object&, float amount, uint32_t kind = 0, size_t inflictor = 0, size_t attacker = 0 );
		// fires its outputs; dies at 0
		void set( uf::Object&, float health, size_t activator = 0 );
	}

	// Source's trigger_hurt: `damage` a second, applied each half second to those inside; one leaving before its first hit is hurt on the way out
	namespace HurtBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float damage = 10.0f; // health a second, negative heals
			float cap = 0.0f; // Source's damagecap; its doubling is not implemented
			uint32_t kind = 0; // uf::damage kinds, Source's damagetype bits

			struct {
				double next = -1.0;
				uf::stl::vector<size_t> hurt; // hurt last time
			} run;
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		void during( uf::Object& );
		void left( uf::Object&, size_t uid );
	}

	// those inside move along `direction`, in its own space, at `speed` at least
	namespace PushBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector3f direction = { 0, 1, 0 };
			float speed = 2.54f; // metres a second

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// raises the velocity's component along the unit `way` to at least `speed`
		pod::Vector3f pushed( const pod::Vector3f& velocity, const pod::Vector3f& way, float speed );
		void during( uf::Object& );
	}

	// those inside fall by their own gravity times `scale`, 0 weightless, restored on leaving; with keep, the world's times `scale`, kept after leaving
	namespace GravityBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float scale = 1.0f;
			bool keep = false; // Source's trigger_gravity

			struct { uf::stl::unordered_map<size_t, pod::Vector3f> had; } run; // gravity on entering, by uid
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		void entered( uf::Object&, size_t uid );
		void left( uf::Object&, size_t uid );
	}

	// moves a subject to its destination target, else to itself, facing the destination's way; with a landmark, keeps its offset from it
	// subjects: those entering its trigger, or on input the activator, the player, or its signal links' targets, Dark's TrapTeleport
	namespace TeleportBehavior {
		enum class Who : uint8_t { TOUCHERS, ACTIVATOR, PLAYER, LINKED };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string destination;
			uf::stl::string landmark;
			Who who = Who::TOUCHERS;
			bool orient = true; // faces as its destination does

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// false: nowhere to go
		bool teleport( uf::Object&, uf::Entity& subject, const uf::stl::string& destination = "" );
		void entered( uf::Object&, size_t uid );
	}

	// removes from the world, on input, its targets or its signal links' targets as Dark's traps do; else those entering its trigger
	// only bodies with mass when `dynamic`; never the player unless `player`
	namespace RemoveBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string targets;
			bool linked = false;
			bool dynamic = true;
			bool player = false;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		bool removes( uf::Object&, uf::Entity& other );
		void entered( uf::Object&, size_t uid );
	}
}
