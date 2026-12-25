#pragma once

// the Dark addon (addons/dark): Thief and System Shock 2 as a game mode. Its readers, classes and loaders register as its library opens (their
// statics); this is what it mounts: dark-object:// (a game's archetypes as descriptions; its archives are mounted as a mission loads)
#include <limen/config.h>

namespace ext {
	namespace lgs {
		void LIMEN_API mountAll();
		void LIMEN_API unmountAll();
	}
}
