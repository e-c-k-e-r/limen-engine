#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/map.h>

// Dark's mission song following the player: sections of samples, each repeated its loop count, then an event picks the next by chance;
// theme markers switch themes as the player enters them. sections play in turn on the emitter's track via sound:PlayTrack, QueueTrack, TrackEnded
// no tick: it polls for the player each tenth of a second with a hook it sends itself; holds nothing a record keeps, so a recreated song starts over
namespace ext {
	namespace SongBehavior {
		// an event's next section, by index, with a chance in hundredths summed over the event's gotos
		struct Goto {
			int32_t section = 0;
			int32_t probability = 100;
			static const uf::property::Table& properties();
		};
		// "": a section ends; a theme or "theme <theme>": the player enters its marker; "begin": the player is first found
		struct Event {
			uf::stl::string event;
			uint32_t flags = 0; // the game's
			uf::stl::vector<Goto> gotos;
			static const uf::property::Table& properties();
		};
		// its first sample repeated `loops` times, then its events, else its song's
		struct Section {
			int32_t id = 0; // the game's
			float volume = 0; // the game's, not applied
			uint32_t loops = 0;
			uf::stl::vector<uf::stl::string> samples; // songs/<sample>.wav of the game's sounds
			uf::stl::vector<Event> events;
			static const uf::property::Table& properties();
		};
		struct Song {
			uf::stl::vector<Event> events; // for sections without their own
			uf::stl::vector<Section> sections;
			static const uf::property::Table& properties();
		};
		// a theme change when the player is within its radius
		struct Marker {
			pod::Vector3f position = {};
			float radius = 0;
			uf::stl::string theme;
			static const uf::property::Table& properties();
		};

		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string song = "song02"; // the one of `songs` it plays
			uf::stl::map<uf::stl::string, Song> songs; // by name
			uf::stl::vector<Marker> markers;

			// runtime state, not properties
			struct {
				int32_t section = 0; // what plays
				uint32_t loop = 0; // repeats so far
				bool begun = false; // the player was found, "begin" fired
				uf::stl::vector<uint8_t> inside; // per marker: the player is within it
			} run;

			static const uf::property::Table& properties();
		);
	}
}
