#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

// lucid's link (a project of its own, linked into a Dreamcast build when it is built beside the engine): a console started by lucid's stub
// is driven over its cable, the PC's `lucid console` one more channel for the engine console's lines, the PC's request to stop a quit
namespace ext {
	namespace lucid {
		// (false where lucid is not built in, and when the program was not started by its stub: booted from a disc, or under dcload)
		extern LIMEN_API bool linked;

		bool LIMEN_API initialize( const limen::stl::string& name );
		// once a frame: what the PC asked of the program
		void LIMEN_API tick();
		// a whole line from the PC's console; and text for it
		bool LIMEN_API read( limen::stl::string& line );
		void LIMEN_API write( const limen::stl::string& text );
	}
}
