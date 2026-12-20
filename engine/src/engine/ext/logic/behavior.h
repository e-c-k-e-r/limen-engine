#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>

namespace uf { namespace record { class Writer; class Reader; } }

// what only passes messages on, counts, waits or picks: relays, quest bits, timers, counters, a map's start, cases (Source's logic_relay, math_counter,
// logic_timer, logic_auto, logic_case; Dark's relay traps and quest bits). Their importers say them as these. None of them ticks: a wait is an input it
// sends itself, ahead on the I/O clock, with a generation (one gone stale since is dropped)
namespace ext {
	// a relay: what it is told it passes on (OnTrigger, and its signals: TurnOn, TurnOff along its links) when it is enabled, not spent, not waiting to
	// pass again and what it requires holds, after its delay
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
			Require require = Require::NONE; // all: each that links to it last sent on; quest: its quest bit is set (notQuest: is not)
			uf::stl::string quest;
			bool forward = false; // Toggle is passed on (Dark's), not its enabled toggled

			// what it is doing (not properties)
			struct {
				bool spent = false, waiting = false, spawned = false;
				bool on = false; // (all it requires sent on, the last it looked)
				uint32_t generation = 0; // (of its passes: an EnableRefire it sent before another is dropped)
				double refireAt = -1.0;
				uf::stl::unordered_map<uf::stl::string, bool> said; // what each that links to it sent last, by its ID (require all)
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// passed on, as its inputs do (activator: what began it); false: it did not pass
		bool pass( uf::Object&, Pass, size_t activator = 0 );
	}

	// a quest bit set and cleared (the I/O's quest bits: Dark's QBName), by its inputs or a use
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

	// OnTimer every `interval` while it is enabled (or a pick between its random bounds; OnTimerLow and OnTimerHigh by turns when it oscillates)
	namespace TimerBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			float interval = 10.0f; // seconds (0.01 the least)
			pod::Vector2f random = { 0, 0 }; // a pick between x and y each time, where y is more than 0
			bool oscillate = false;

			struct {
				bool high = false; // (its next is OnTimerHigh)
				uint32_t generation = 0; // (of its fires: one sent before a reset is dropped)
				double next = -1.0; // when it fires (the I/O clock; less than 0: not set)
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// what it fires next, from now: a pick between its bounds, else its interval
		float interval( const Metadata& );
	}

	// a number added to, taken from, set: OutValue each time, OnHitMin / OnHitMax as it gets to its bounds (once until it leaves them; both 0: unbounded)
	namespace CounterBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float value = 0.0f; // what it starts at, and is
			float min = 0.0f, max = 0.0f;
			bool enabled = true;

			struct {
				bool hitMin = false, hitMax = false;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// it is this now (held to its bounds), its outputs fired
		void update( uf::Object&, float value, size_t activator = 0 );
	}

	// its scene's start: OnNewGame (a fresh start) or OnLoadGame (loaded from a record), then OnMapSpawn, once
	namespace AutoBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool remove = false; // gone once it has fired
			uf::stl::string globalState; // (Source's globalstate: there are no global states, it is not read)

			struct { bool fired = false, restored = false; } run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
	}

	// a value to its case: OnCase01..16 of the one it is (any case), else OnDefault; or a case picked at random (a shuffle: none again until each has been)
	namespace CaseBehavior {
		constexpr size_t CASES = 16;
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<uf::stl::string> cases; // the nth is OnCase n+1's ("": none)

			struct {
				uf::stl::vector<uint8_t> shuffle; // the cases left of a shuffle
				int32_t last = -1; // the last a shuffle picked
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// the case a value is (-1: none)
		int32_t match( const Metadata&, const uf::stl::string& value );
		// what PickRandomShuffle picks of the cases it has outputs of, given a random number (-1: none)
		int32_t shuffle( Metadata&, const uf::stl::vector<uint8_t>& cases, uint32_t random );
	}
}
