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

// what touches a volume, what it lets in, what it does to what is in it, and health (Source's trigger_*, filter_*; Dark's tripwires and traps). Their importers
// say them as these. A Trigger keeps who is in it and ticks only while someone is (a touch wakes it); its effects are behaviors of its entity that it tells
// who comes and goes, and that it runs while it is awake
namespace ext {
	// what is in its body: who comes in and leaves (as `who` and its filter take them), OnTrigger at the first and again every `wait` while anyone is, and
	// its signals as they come and go (Dark's: on, off along its links). Once: nothing more after its first OnTrigger
	namespace TriggerBehavior {
		enum Who : uint32_t { PLAYERS = 1, NPCS = 2, PHYSICS = 8, ALL = 64 };
		enum class Signal : uint8_t { ON, OFF, NONE };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			uint32_t who = PLAYERS; // flags: players 1, npcs 2, physics 8 (what has a body with mass), all 64
			uf::stl::string filter; // a Filter's name: only what it passes
			float wait = 0.2f; // seconds between its OnTriggers while it is touched
			bool once = false; // nothing more after its first OnTrigger
			Signal enter = Signal::ON, exit = Signal::NONE; // the signal as something comes in, as it leaves
			bool mono = false; // signals only as the first comes in and the last leaves
			bool invert = false; // on signalled as off, off as on

			// what it is doing (not properties)
			struct {
				uf::stl::vector<size_t> touching; // (uids, in the order they came)
				double next = -1.0; // when it may say OnTrigger again (the I/O clock)
				bool spent = false;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// what is in it now (uids), and what came in and left since it last looked (`through`): who came, who left, its outputs, signals and effects
		void update( uf::Object&, const uf::stl::vector<size_t>& inside, const uf::stl::vector<size_t>& through = {} );
		// whether it takes something in: its kind of body per `who`, and its filter
		bool takes( uf::Object&, uf::Entity& other );
		// all leave (its outputs and effects told), as when it is disabled
		void empty( uf::Object& );
		// who is in it (none: it is not a trigger)
		const uf::stl::vector<size_t>& touching( uf::Object& );
		// the collision mask of its body: what touches it per `who`
		uint32_t maskOf( uint32_t who );
	}

	// what is let in: by name, by class, by other filters (all of them, or any); negated. One with none set lets all in
	namespace FilterBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<uf::stl::string> names; // (any case, a trailing *)
			uf::stl::vector<uf::stl::string> classes;
			uf::stl::vector<uf::stl::string> members; // other filters, by name
			bool any = false; // one of its members passing is enough
			bool negate = false;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		bool passes( uf::Object& filter, uf::Entity& other, size_t depth = 0 );
		// the Filter a name names, as `from` would find it (none: everything passes)
		bool passes( uf::Entity& from, const uf::stl::string& name, uf::Entity& other );
	}

	// health: what damage takes (uf::damage::apply) and what heals; at 0 it is dead (one with none to begin with cannot be hurt)
	namespace HealthBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float health = 0.0f;
			float max = 0.0f; // the most it has (0: what it starts with)

			struct {
				bool dead = false;
				std::function<void( uf::Object&, size_t )> died; // told as it dies, and by whom (a Breakable of it)
			} run;
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// `amount` taken (less than 0: given, up to its most), of a kind, by `inflictor` for `attacker` (uids): false where it has none to take or give
		bool hurt( uf::Object&, float amount, uint32_t kind = 0, size_t inflictor = 0, size_t attacker = 0 );
		// it has this much (its outputs fired; at 0 it dies)
		void set( uf::Object&, float health, size_t activator = 0 );
	}

	// damage to what is in its trigger, `damage` a second taken each half second (Source's trigger_hurt); one that leaves before its first is hurt as it goes
	namespace HurtBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float damage = 10.0f; // health a second (less than 0: given)
			float cap = 0.0f; // (Source's damagecap: the most its doubling goes to; its doubling is not done)
			uint32_t kind = 0; // uf::damage's kinds (Source's damagetype bits)

			struct {
				double next = -1.0; // when it hurts next
				uf::stl::vector<size_t> hurt; // (those it hurt the last time)
			} run;
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		void during( uf::Object& );
		void left( uf::Object&, size_t uid );
	}

	// what is in its trigger goes along `direction` at `speed` at least (in its own space: it turns with it)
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
		// a velocity raised to go along a way at a speed (unit way)
		pod::Vector3f pushed( const pod::Vector3f& velocity, const pod::Vector3f& way, float speed );
		void during( uf::Object& );
	}

	// what comes into its trigger falls by its own gravity times `scale` (0: weightless), put back as it leaves; kept: the world's times `scale`, as it is after
	namespace GravityBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float scale = 1.0f;
			bool keep = false; // what it gives stays as it leaves (Source's trigger_gravity)

			struct { uf::stl::unordered_map<size_t, pod::Vector3f> had; } run; // (each one's own gravity as it came in, by uid)
			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		void entered( uf::Object&, size_t uid );
		void left( uf::Object&, size_t uid );
	}

	// what is moved to its destination (a target; none: where it is), facing as it does (not with a landmark: kept where it was from the landmark):
	// what comes into its trigger, or as it is told what began it, the player, or what its signal links point at (Dark's TrapTeleport)
	namespace TeleportBehavior {
		enum class Who : uint8_t { TOUCHERS, ACTIVATOR, PLAYER, LINKED };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string destination;
			uf::stl::string landmark;
			Who who = Who::TOUCHERS;
			bool orient = true; // it faces as its destination does

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// one moved (true: it had somewhere to go)
		bool teleport( uf::Object&, uf::Entity& subject, const uf::stl::string& destination = "" );
		void entered( uf::Object&, size_t uid );
	}

	// what is taken out of the world: what its targets name, or what its signal links point at (Dark's traps), as it is told; else what comes into its trigger.
	// Only what has a body with mass where `dynamic`; never the player unless `player`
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
		// whether it may take this out
		bool removes( uf::Object&, uf::Entity& other );
		void entered( uf::Object&, size_t uid );
	}
}
