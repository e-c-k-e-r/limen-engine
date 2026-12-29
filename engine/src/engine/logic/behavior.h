#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/unordered_map.h>

namespace limen { namespace record { class Writer; class Reader; } }

// logic entities: relays, quest bits, timers, counters, map start, cases; Source's logic_* and math_counter, Dark's relay traps and quest bits
// none ticks: a wait is an input sent to itself on the I/O clock, tagged with a generation so a stale one is dropped
namespace limen {
	// passes OnTrigger and its signals on when enabled, not spent, not waiting and its requirement holds, after its delay
	namespace RelayBehavior {
		enum class Refire : uint8_t { WAIT, FAST };
		enum class Require : uint8_t { NONE, ALL, QUEST, NOT_QUEST };
		enum class Pass : uint8_t { ON, OFF, TOGGLE };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool enabled = true;
			bool once = false; // spent once it has passed
			Refire refire = Refire::WAIT; // wait: it does not pass again until its outputs' longest delay has gone by
			float delay = 0.0f; // seconds, on each of its links' own
			bool invert = false; // on passes as off, off as on
			Require require = Require::NONE; // all: every sender last sent on; quest: its quest bit is set; notQuest: unset
			limen::stl::string quest;
			bool forward = false; // Dark's: Toggle is passed on instead of toggling enabled

			// runtime state, not properties
			struct {
				bool spent = false, waiting = false, spawned = false;
				bool on = false; // every required input last sent on
				uint32_t generation = 0; // of its passes: a stale EnableRefire is dropped
				double refireAt = -1.0;
				limen::stl::unordered_map<limen::stl::string, bool> lastSent; // by sender ID, for require all
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// false: it did not pass
		bool pass( limen::Object&, Pass, size_t activator = 0 );
	}

	// sets and clears an I/O quest bit, Dark's QBName, by input or use
	namespace QuestBitBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string name;
			int32_t value = 1; // what TurnOn sets it to
			bool use = false; // a use sets it
			int32_t initial = -1; // what it is set to as its scene starts (Source's env_global's initial state); less than 0 left

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	// OnTimer every interval or random pick while enabled; OnTimerLow and OnTimerHigh by turns when oscillating
	namespace TimerBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool enabled = true;
			float interval = 10.0f; // seconds, at least 0.01
			pod::Vector2f random = { 0, 0 }; // picked between x and y when y > 0
			bool oscillate = false;

			struct {
				bool high = false; // next is OnTimerHigh
				uint32_t generation = 0; // of its fires: one from before a reset is dropped
				double next = -1.0; // I/O clock, < 0: unset
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// seconds to the next fire: a random pick, else the interval
		float interval( const State& );
	}

	// a number: OutValue on each change, OnHitMin / OnHitMax once on reaching a bound until it leaves; both bounds 0: unbounded
	namespace CounterBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float value = 0.0f; // initial and current
			float min = 0.0f, max = 0.0f;
			bool enabled = true;

			struct {
				bool hitMin = false, hitMax = false;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// sets the value clamped to its bounds and fires its outputs
		void update( limen::Object&, float value, size_t activator = 0 );
	}

	// at scene start, once: OnNewGame or OnLoadGame when restored from a record, then OnMapSpawn
	namespace AutoBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool remove = false; // removed once fired
			limen::stl::string globalState; // Source's globalstate, unread: there are no global states

			struct { bool fired = false, restored = false; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	// OnCase01..16 for the case-insensitive match of a value, else OnDefault; or a random case, a shuffle repeating none until all have fired
	namespace CaseBehavior {
		constexpr size_t CASES = 16;
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<limen::stl::string> cases; // nth is OnCase n+1, "": none

			struct {
				limen::stl::vector<uint8_t> shuffle; // cases left in the shuffle
				int32_t last = -1;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// -1: no match
		int32_t match( const State&, const limen::stl::string& value );
		// PickRandomShuffle's pick among the cases with outputs; -1: none
		int32_t shuffle( State&, const limen::stl::vector<uint8_t>& cases, uint32_t random );
	}
}
