#pragma once

#include <limen/config.h>

namespace limen {
	class Entity;
	namespace viewpoint {
		// what the scene is seen from in place of the player's eye: a ViewpointBehavior's that is on (the latest), NULL none
		limen::Entity* LIMEN_API current();
		// whether the player is held where it is meanwhile (its input not read)
		bool LIMEN_API holds();
	}
}
