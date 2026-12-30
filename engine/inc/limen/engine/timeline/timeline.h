#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <functional>
#include <memory>

namespace limen { namespace record { class Writer; class Reader; } }

// timelines: what happens when, from a start, to named actors (a scene's script: Source's choreographed scenes). An actor says a line (its sound, its
// caption shown while it lasts), plays a clip once (a gesture over what it plays), walks or runs to a target, turns to face one, looks at one; a
// numbered trigger is fired; its timeline entity
// tells as it starts, as each trigger comes, and as it ends. Names "!target1".."!target8" are its entity's `targets`
namespace limen {
	namespace timeline {
		struct LIMEN_API Event {
			enum Kind : uint8_t { SAY, FIRE, PLAY, MOVE, FACE, LOOK };
			Kind kind = SAY;
			float start = 0.0f, end = -1.0f; // seconds from its start; -1: an instant
			limen::stl::string actor; // who: a target of the I/O's (none: its timeline's entity)
			limen::stl::string what; // a line's sound (a sound ref), a trigger's number, a clip (or activity) played, a target gone to or faced
			float number = 0.0f; // a move's: 1 runs; a play's: 1 a gesture, laid over what it plays
			limen::stl::string caption; // a line's words, shown while it lasts ("": none)
		};
		struct LIMEN_API Timeline {
			limen::stl::vector<Event> events; // by their start
			float length = 0.0f; // seconds: where it ends
		};
		// a source of them by name, under a key (none: taken away), asked in the order given; an importer's (Source's .vcd)
		using Source = std::function<bool( const limen::stl::string& name, Timeline& out )>;
		void LIMEN_API sources( const limen::stl::string& key, Source );
		bool LIMEN_API load( const limen::stl::string& name, Timeline& out );
	}

	// an entity that plays a timeline: Start, Pause, Resume, Cancel; OnStart, OnTrigger<n>, OnCompletion, OnCanceled
	namespace TimelineBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string file; // its timeline, by name (limen::timeline::load)
			limen::stl::vector<limen::stl::string> targets; // what its names !target1..!target8 are

			// runtime state, not properties: what is loaded, whether it plays, from when (the I/O clock), what is next
			struct {
				std::shared_ptr<limen::timeline::Timeline> timeline;
				bool playing = false, paused = false;
				double started = 0.0, paused_at = 0.0;
				size_t next = 0;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		bool LIMEN_API start( limen::Object& ); // false: no timeline of its name
		void LIMEN_API cancel( limen::Object& );
	}
}
