#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>

namespace uf { namespace record { class Writer; class Reader; } }

// logic entities: relays, quest bits, timers, counters, map start, cases; Source's logic_* and math_counter, Dark's relay traps and quest bits
// none ticks: a wait is an input sent to itself on the I/O clock, tagged with a generation so a stale one is dropped
namespace ext {
	// passes OnTrigger and its signals on when enabled, not spent, not waiting and its requirement holds, after its delay
	namespace RelayBehavior {
		enum class Refire : uint8_t { WAIT, FAST };
		enum class Require : uint8_t { NONE, ALL, QUEST, NOT_QUEST };
		enum class Pass : uint8_t { ON, OFF, TOGGLE };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			bool once = false; // spent once it has passed
			Refire refire = Refire::WAIT; // wait: it does not pass again until its outputs' longest delay has gone by
			float delay = 0.0f; // seconds, on each of its links' own
			bool invert = false; // on passes as off, off as on
			Require require = Require::NONE; // all: every sender last sent on; quest: its quest bit is set; notQuest: unset
			uf::stl::string quest;
			bool forward = false; // Dark's: Toggle is passed on instead of toggling enabled

			// runtime state, not properties
			struct {
				bool spent = false, waiting = false, spawned = false;
				bool on = false; // every required input last sent on
				uint32_t generation = 0; // of its passes: a stale EnableRefire is dropped
				double refireAt = -1.0;
				uf::stl::unordered_map<uf::stl::string, bool> lastSent; // by sender ID, for require all
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// false: it did not pass
		bool pass( uf::Object&, Pass, size_t activator = 0 );
	}

	// sets and clears an I/O quest bit, Dark's QBName, by input or use
	namespace QuestBitBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string name;
			int32_t value = 1; // what TurnOn sets it to
			bool use = false; // a use sets it

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
	}

	// OnTimer every interval or random pick while enabled; OnTimerLow and OnTimerHigh by turns when oscillating
	namespace TimerBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			float interval = 10.0f; // seconds, at least 0.01
			pod::Vector2f random = { 0, 0 }; // picked between x and y when y > 0
			bool oscillate = false;

			struct {
				bool high = false; // next is OnTimerHigh
				uint32_t generation = 0; // of its fires: one from before a reset is dropped
				double next = -1.0; // I/O clock, < 0: unset
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// seconds to the next fire: a random pick, else the interval
		float interval( const Metadata& );
	}

	// a number: OutValue on each change, OnHitMin / OnHitMax once on reaching a bound until it leaves; both bounds 0: unbounded
	namespace CounterBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float value = 0.0f; // initial and current
			float min = 0.0f, max = 0.0f;
			bool enabled = true;

			struct {
				bool hitMin = false, hitMax = false;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// sets the value clamped to its bounds and fires its outputs
		void update( uf::Object&, float value, size_t activator = 0 );
	}

	// at scene start, once: OnNewGame or OnLoadGame when restored from a record, then OnMapSpawn
	namespace AutoBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool remove = false; // removed once fired
			uf::stl::string globalState; // Source's globalstate, unread: there are no global states

			struct { bool fired = false, restored = false; } run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
	}

	// OnCase01..16 for the case-insensitive match of a value, else OnDefault; or a random case, a shuffle repeating none until all have fired
	namespace CaseBehavior {
		constexpr size_t CASES = 16;
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<uf::stl::string> cases; // nth is OnCase n+1, "": none

			struct {
				uf::stl::vector<uint8_t> shuffle; // cases left in the shuffle
				int32_t last = -1;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// -1: no match
		int32_t match( const Metadata&, const uf::stl::string& value );
		// PickRandomShuffle's pick among the cases with outputs; -1: none
		int32_t shuffle( Metadata&, const uf::stl::vector<uint8_t>& cases, uint32_t random );
	}
}
