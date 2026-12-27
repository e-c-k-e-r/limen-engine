#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/description/description.h>

namespace ext {
	namespace valve {
		// a soundscape of the mounted games' scripts (scripts/soundscapes_manifest.txt's files, then the map's own scripts/soundscapes_<map>.txt) by
		// name, any case, as the engine's soundscape's loops and random sounds, those of the soundscapes it plays flattened into it; false if none has it
		bool soundscape( const limen::stl::string& name, const limen::stl::string& map, limen::description::Builder& );
	}
}
#endif
