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
			// weapon_portalgun's own over describeItem's: its shots fly as Portal's (3000 units a second, the portal put as one gets there), fizzle where
			// none fits, its quick info's brackets; a map's CanFirePortal1 (on unless 0) and CanFirePortal2 (off unless 1), else both
			void describeGun( limen::description::Builder&, const Entity* keys );
			// the model one of Portal's classes has where its map gives none ("": none): prop_portal_stats_display's round elevator body (an exit
			// elevator's, Test Chamber 13's)
			limen::stl::string modelOf( const limen::stl::string& classname );
		}
	}
}
#endif
