#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/map.h>

// a song that follows the player (Dark's: a mission's song of sections, each a sample played its repeat count and then where an event of it goes, by
// chance; places that change its theme as the player comes into them): its sections played one after another on its emitter's track (sound:PlayTrack, QueueTrack,
// TrackEnded). It does not tick: it looks for the player a tenth of a second at a time (a hook it sends itself). What it plays begins again where it is
// recreated (it holds nothing a record keeps)
namespace ext {
	namespace SongBehavior {
		// where an event goes: a section of its song (by its place), by chance (hundredths, added up over its event's)
		struct Goto {
			int32_t section = 0;
			int32_t probability = 100;
			static const uf::property::Table& properties();
		};
		// what an event does: "" a section's end, a theme's (or "theme <theme>") as the player comes into its place, "begin" as the player is first found
		struct Event {
			uf::stl::string event;
			uint32_t flags = 0; // (the game's)
			uf::stl::vector<Goto> gotos;
			static const uf::property::Table& properties();
		};
		// a part of a song: its first sample, played again as many times as its loops say, then its events (else its song's)
		struct Section {
			int32_t id = 0; // (the game's)
			float volume = 0; // (the game's, not applied)
			uint32_t loops = 0;
			uf::stl::vector<uf::stl::string> samples; // songs/<sample>.wav of the game's sounds
			uf::stl::vector<Event> events;
			static const uf::property::Table& properties();
		};
		struct Song {
			uf::stl::vector<Event> events; // what a section does that has none of its own
			uf::stl::vector<Section> sections;
			static const uf::property::Table& properties();
		};
		// a place that changes its theme: the player within its radius of it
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
			uf::stl::string song = "song02"; // which of its songs it plays
			uf::stl::map<uf::stl::string, Song> songs; // by name
			uf::stl::vector<Marker> markers;

			// what it is doing (not properties)
			struct {
				int32_t section = 0; // what plays
				uint32_t loop = 0; // how many times it has played again
				bool begun = false; // (the player was found: its begin)
				uf::stl::vector<uint8_t> inside; // the player is in each marker's place
			} run;

			static const uf::property::Table& properties();
		);
	}
}
