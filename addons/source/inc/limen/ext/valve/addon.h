#pragma once

// the Source addon (addons/source): Half-Life 2 and its kin as a game mode. Its readers, classes and loaders register as its library opens
// (their statics); this is what it mounts: the config's games and VPKs (engine.ext.valve.games, .vpks) and valve-item://
#include <limen/config.h>

namespace ext {
	namespace valve {
		void LIMEN_API mountAll();
		void LIMEN_API unmountAll();
	}
}
