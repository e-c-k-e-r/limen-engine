// Portal's own entities as the engine's, following its server's prop_portal.cpp, func_noportal_volume.cpp, func_portal_bumper.cpp,
// trigger_portal_cleanser.cpp, func_portal_detector.cpp; metres, seconds
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/portal.h>
#include <limen/ext/valve/common.h>
#include <limen/utils/string/ext.h>

namespace {
	using Entity = ext::valve::Entity;
	using Builder = limen::description::Builder;
	constexpr uint32_t PLAYERS = 1; // trigger `who`
	// its frame's look: PortalRefract's stage 2 of portalstaticoverlay_1 (the blue) and _2 (the orange): noise-blur-256x256 through the colour's ramp, 4 times
	void framed( Builder& b, bool second ) {
		b.set( "portal.noise", limen::stl::string( "valve://materials/models/portals/noise-blur-256x256.vtf" ) );
		b.set( "portal.ramp", limen::stl::string( second ? "valve://materials/models/portals/portal-orange-color.vtf" : "valve://materials/models/portals/portal-blue-color.vtf" ) );
		b.set( "portal.brightness", 4.0f );
		b.set( "portal.color", second ? pod::Vector4f{ 1.0f, 0.63f, 0.13f, 1.0f } : pod::Vector4f{ 0.25f, 0.63f, 1.0f, 1.0f } ); // (its orange, its blue: where its pictures are not)
	}
}

bool ext::valve::portal::game( const limen::graph::ImportContext& import ) { return import.model && ext::valve::gameOf( import.model->uri ) == "portal"; }

bool ext::valve::portal::describesClass( const limen::stl::string& classname ) {
	return classname == "prop_portal" || classname == "func_noportal_volume" || classname == "func_portal_bumper" || classname == "trigger_portal_cleanser"
		|| classname == "func_portal_detector";
}

bool ext::valve::portal::describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, Builder& b, int flags ) {
	const auto classname = keys.text( "classname" );
	// a portal: a pair by linkage group, the second its orange; its angles face it out of the surface it is on (Source's forward its +z, up its +y)
	if ( classname == "prop_portal" ) {
		const bool second = keys.number( "PortalTwo", 0.0 ) != 0.0;
		b.set( "portal.group", (int32_t) keys.number( "LinkageGroupID", 0.0 ) );
		b.set( "portal.second", second );
		b.set( "portal.open", keys.number( "Activated", 0.0 ) != 0.0 );
		b.set( "portal.edge", limen::stl::string( second ? "portal_2_edge" : "portal_1_edge" ) ); // (its particles round it)
		::framed( b, second );
		b.behavior( "PortalBehavior" );
		return true;
	}
	// where no portal may be put while it is active (flag 1: inactive at first); its box a body that meets nothing. A bumper's too: the gun's fit
	// moves a portal out of it as out of an edge it overhangs (Portal moves one out of a bumper; it refuses one in a no-portal volume)
	if ( classname == "func_noportal_volume" || classname == "func_portal_bumper" ) {
		b.set( "noPortal.active", ( flags & 1 ) == 0 );
		if ( !keys.bodied ) {
			keys.bodied = true;
			if ( bounds ) ext::valve::boxed( b, *bounds );
			else b.set( "physics.type", "bounding box" );
			b.set( "physics.mass", 0.0f );
			b.set( "physics.category", "trigger" );
			b.set( "physics.mask", "none" );
		}
		b.behavior( "NoPortalBehavior" );
		return true;
	}
	// what tells when a portal of its group (LinkageGroupID) is put where its box is (func_portal_detector.cpp; flag 1 inactive at first)
	if ( classname == "func_portal_detector" ) {
		b.set( "portalDetector.active", ( flags & 1 ) == 0 );
		b.set( "portalDetector.group", (int32_t) keys.number( "LinkageGroupID", 0.0 ) );
		if ( !keys.bodied ) {
			keys.bodied = true;
			if ( bounds ) ext::valve::boxed( b, *bounds );
			else b.set( "physics.type", "bounding box" );
			b.set( "physics.mass", 0.0f );
			b.set( "physics.category", "trigger" );
			b.set( "physics.mask", "none" );
		}
		b.behavior( "PortalDetectorBehavior" );
		return true;
	}
	// its emancipation grid: a gun's portals close as its carrier passes, what is loose is taken out (its cubes told apart)
	if ( classname == "trigger_portal_cleanser" ) {
		ext::valve::triggered( b, keys, flags, bounds, ext::valve::triggeredBy( flags, PLAYERS ) );
		b.set( "cleanser.box", limen::stl::string( "prop_weighted_cube" ) );
		b.behavior( "CleanserBehavior" );
		return true;
	}
	return false;
}
#endif
