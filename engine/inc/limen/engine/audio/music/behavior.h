#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/map.h>

// adaptive music: a song's sections in turn from the first, each its sound played `plays` times; what follows a section is chosen as it begins, by
// chance among the gotos of its events (its own, else its song's): "begin", then "theme <theme>" of the theme the listener is in. a theme comes
// from `theme` at the start, a zone the listener's head enters (another than the one that set it), or the Theme input; the Event input sends any
// event. what plays is never cut: the next is queued on the emitter's track as it ends (sound:PlayTrack, QueueTrack, TrackEnded)
// no tick: it polls for the player each tenth of a second with a hook it sends itself; holds nothing a record keeps, so a recreated one starts over
namespace limen {
	namespace MusicBehavior {
		// an event's next section, by index, with a chance in hundredths summed over the event's gotos
		struct LIMEN_API Goto {
			int32_t section = 0;
			int32_t probability = 100;
			static const limen::property::Table& properties();
		};
		// "begin": a section begins; "theme <theme>": it begins, or the listener takes on the theme; else what the Event input sends
		struct LIMEN_API Event {
			limen::stl::string event;
			limen::stl::vector<Goto> gotos;
			static const limen::property::Table& properties();
		};
		// its sound played `plays` times; none: it passes straight on
		struct Section {
			limen::stl::string sound; // a sound ref
			uint32_t plays = 1;
			limen::stl::vector<Event> events;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API Song {
			limen::stl::vector<Event> events; // for sections without their own
			limen::stl::vector<Section> sections;
			static const limen::property::Table& properties();
		};
		// a theme the listener takes on as its head comes within it
		struct LIMEN_API Zone {
			pod::Vector3f position = {};
			float radius = 0;
			limen::stl::string theme;
			static const limen::property::Table& properties();
		};

		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string song; // the one of `songs` it plays
			limen::stl::map<limen::stl::string, Song> songs; // by name
			limen::stl::vector<Zone> zones;
			limen::stl::string theme; // the listener's from the start; none: from the first zone or Theme input

			// runtime state, not properties
			struct {
				int32_t section = -1; // the last begun, -1 before the first
				int32_t next = 0; // what follows it
				uint32_t plays = 0; // its plays left
				limen::stl::string theme; // the listener's
				int32_t zone = -1; // the zone that set it
			} run;

			static const limen::property::Table& properties();
		);
	}
}
