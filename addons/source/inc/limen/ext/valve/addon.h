#pragma once

// the Source addon (addons/source): Half-Life 2 and its kin as a game mode. Its readers, classes and loaders register as its library opens
// (their statics); this is what it mounts: the config's games and VPKs (engine.ext.valve.games, .vpks) and valve-item://
#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace ext {
	namespace valve {
		void mountAll();
		void unmountAll();
		// a map's game read first, then the games it searches (its gameinfo.txt's search paths: Portal's portal, then hl2), then the others in the config's
		// order, as Source reads a game's files only through its own paths: Episode Two's decayed wall is not Portal's. A map of no game it mounted (a
		// scene's own) puts them back in the config's order. Its game's folder ("Portal/portal"), empty if none
		limen::stl::string preferGameOf( const limen::stl::string& map );
	}
}
