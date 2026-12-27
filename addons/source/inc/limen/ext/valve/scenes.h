#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/timeline/timeline.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

// Source's choreographed scenes (scenes/*.vcd, compiled into each game's scenes/scenes.image: binary VCDs, most LZMA packed) as the engine's timelines
// (limen::timeline): their lines (speak: its sound script, its closed caption) and their triggers (firetrigger); faces, gestures, looks, moves and
// the rest are not. A name as a map gives it: scenes/test_chamber/ai_00_a_entry.vcd
namespace ext {
	namespace valve {
		// a scene of a scenes.image's bytes; false: not in it, or not read whole
		bool sceneOf( const limen::stl::vector<uint8_t>& image, const limen::stl::string& name, limen::timeline::Timeline& out );
		// of every mounted game's scenes.image, the first that has it
		bool scene( const limen::stl::string& name, limen::timeline::Timeline& out );
		// a closed caption's words by its token (a sound script's name), every mounted game's resource/closecaption_english.txt; "": none
		limen::stl::string caption( const limen::stl::string& token );
	}
}
#endif
