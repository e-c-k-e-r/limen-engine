#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a node's entity drawn with each of a list of its graph's meshes in turn, one every `rate` seconds, forward or back as inputs start and turn it (Dark's
// TweqModels import as one). at an end it stops there, loops round, bounces back, or returns once and stops at the first; it shows its node's own mesh until it steps
// none ticks: a step is an input sent to itself on the I/O clock, tagged with a generation so a stale one is dropped
namespace limen {
	namespace FlipbookBehavior {
		enum class End : uint8_t { STOP, LOOP, BOUNCE, RETURN };
		enum class Signals : uint8_t { NONE, FORWARD, INVERTED };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<limen::stl::string> models; // meshes of its graph's model, by key; none: nothing drawn
			float rate = 0.1f; // seconds each shows
			End end = End::STOP;
			bool random = false; // each step another at random
			bool on = false; // stepping from the start
			bool reverse = false; // toward the first
			int32_t frame = 0; // where it starts
			Signals signals = Signals::NONE; // what TurnOn and TurnOff do: step forward and back, or the other way round
			bool use = false; // a use of it shows its next, round to its first after its last (System Shock 2's PictureSwap: a picture frame's)

			// runtime state, not properties
			struct {
				int32_t frame = 0;
				bool on = false, reverse = false;
				bool shown = false; // a step showed `frame`
				bool hidden = false; // by a model of none
				bool restored = false; // from a record, not its properties
				uint32_t generation = 0; // of its steps: one sent before a stop or turn is dropped
				double last = -1.0; // I/O clock at its last step
				float carry = 0.0f; // seconds since it, toward the next
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// on, toward the last or the first, from where it is
		void go( limen::Object&, bool forward );
		// on as it was going
		void start( limen::Object& );
		// off where it is
		void stop( limen::Object& );
	}
}
