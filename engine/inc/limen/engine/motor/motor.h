#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/transform.h>

#include <cstdint>

namespace pod { struct PhysicsBody; }

// what walks (the player, an NPC) over what is under and before it: its body's shape swept through the world (limen::physics::sweep), the physics
// moving it after. One for whatever walks, driven by what it means to do (an input's, a path's)
namespace limen {
	namespace motor {
		// what its step did: how far it rose (up a step; less than 0: dropped down one), and whether it stands
		struct Step { float rose = 0.0f; bool grounded = false; };
		struct Walk {
			pod::Vector3f way = {}; // across, as far as it means to go this tick (a little further: it is stopped short of a riser)
			bool stood = false; // on the ground last tick
			float step = 0.45f; // how high a step it goes up or down (m)
			float ground = 0.7f; // how far up a surface's normal is to stand on it
			uint32_t mask = 0; // what it walks on and into
			float fall = 0.0f; // how far it falls this tick (m; none: it does not land by its foot's square, the player's alone)
		};
		// up, from the ground: held back on its way by what it can't stand on (a riser, not a ramp nor a lip it rides), going further from as high
		// as a step over it, onto ground no higher than the step: it is put up there. Down: stood last tick, not now, not rising faster than a walk
		// carries it: ground within a step under it, it is put down onto it (a stair down, a ramp's crest); not in the air (a jump's end is its own)
		Step LIMEN_API walk( pod::PhysicsBody& body, pod::Transform<>& transform, const Walk& );
	}
}
