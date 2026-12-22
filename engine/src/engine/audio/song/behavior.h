#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/map.h>

// Dark's mission song following the player: sections of samples, each repeated its loop count, then an event picks the next by chance;
// theme markers switch themes as the player enters them. sections play in turn on the emitter's track via sound:PlayTrack, QueueTrack, TrackEnded
// no tick: it polls for the player each tenth of a second with a hook it sends itself; holds nothing a record keeps, so a recreated song starts over
namespace limen {
	namespace SongBehavior {
		// an event's next section, by index, with a chance in hundredths summed over the event's gotos
		struct Goto {
			int32_t section = 0;
			int32_t probability = 100;
			static const limen::property::Table& properties();
		};
		// "": a section ends; a theme or "theme <theme>": the player enters its marker; "begin": the player is first found
		struct Event {
			limen::stl::string event;
			uint32_t flags = 0; // the game's
			limen::stl::vector<Goto> gotos;
			static const limen::property::Table& properties();
		};
		// its first sample repeated `loops` times, then its events, else its song's
		struct Section {
			int32_t id = 0; // the game's
			float volume = 0; // the game's, not applied
			uint32_t loops = 0;
			limen::stl::vector<limen::stl::string> samples; // songs/<sample>.wav of the game's sounds
			limen::stl::vector<Event> events;
			static const limen::property::Table& properties();
		};
		struct Song {
			limen::stl::vector<Event> events; // for sections without their own
			limen::stl::vector<Section> sections;
			static const limen::property::Table& properties();
		};
		// a theme change when the player is within its radius
		struct Marker {
			pod::Vector3f position = {};
			float radius = 0;
			limen::stl::string theme;
			static const limen::property::Table& properties();
		};

		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string song = "song02"; // the one of `songs` it plays
			limen::stl::map<limen::stl::string, Song> songs; // by name
			limen::stl::vector<Marker> markers;

			// runtime state, not properties
			struct {
				int32_t section = 0; // what plays
				uint32_t loop = 0; // repeats so far
				bool begun = false; // the player was found, "begin" fired
				limen::stl::vector<uint8_t> inside; // per marker: the player is within it
			} run;

			static const limen::property::Table& properties();
		);
	}
}
