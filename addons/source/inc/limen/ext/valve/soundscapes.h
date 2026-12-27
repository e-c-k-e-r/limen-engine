#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/description/description.h>

namespace ext {
	namespace valve {
		// a soundscape of the mounted games' scripts (scripts/soundscapes_manifest.txt's files, then the map's own scripts/soundscapes_<map>.txt) by
		// name, any case, as the engine's soundscape's loops and random sounds, those of the soundscapes it plays flattened into it; false if none has it
		bool soundscape( const limen::stl::string& name, const limen::stl::string& map, limen::description::Builder& );
		// metres a sound of a soundlevel (dB) is heard whole to, then less as one over the distance: 36 inches at 60 dB, ten times as far for each 20 dB
		// more (Source's SNDLVL_TO_DIST_MULT); 0 or none: NAN
		float soundlevelDistance( float decibels );
		// an entity that plays sounds (AudioEmitterBehavior): a file it plays that has no soundlevel of its own is heard as Source's EmitSound_t's,
		// SNDLVL_NORM (a door's, a button's)
		void sounding( limen::description::Builder& );
	}
}
#endif
