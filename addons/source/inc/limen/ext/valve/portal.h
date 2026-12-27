#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/ext/valve/classes.h>

// Portal's own entities (the game's, over Source's: classes.cpp asks these first) as the engine's: its portals and their frames, where no portal may
// be put, its emancipation grid, what tells of portals put in it
namespace ext {
	namespace valve {
		namespace portal {
			bool describesClass( const limen::stl::string& classname );
			// a map of Portal's (ext::valve::gameOf its file); what the player lifts there, kilograms (portal_player.cpp's PORTAL_PLAYER_MAX_LIFT_MASS:
			// Half-Life 2's is 35)
			bool game( const limen::graph::ImportContext& import );
			constexpr float LIFT_MASS = 85.0f;
			// false: none of Portal's
			bool describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, limen::description::Builder& b, int flags );
		}
	}
}
#endif
