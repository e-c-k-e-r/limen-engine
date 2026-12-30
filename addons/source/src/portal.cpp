// Portal's own entities as the engine's, following its server's prop_portal.cpp, func_noportal_volume.cpp, func_portal_bumper.cpp,
// trigger_portal_cleanser.cpp, func_portal_detector.cpp; metres, seconds
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/portal.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/mdl.h>
#include <limen/engine/inventory/behavior.h>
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
		// heard and seen as it opens and as it closes or leaves (prop_portal.cpp's Portal.open_blue / open_red, DoFizzleEffect's _success, _close)
		b.set( "portal.sounds.open", limen::stl::string( second ? "script:Portal.open_red" : "script:Portal.open_blue" ) );
		b.set( "portal.sounds.close", limen::stl::string( second ? "script:Portal.close_red" : "script:Portal.close_blue" ) );
		b.set( "portal.sounds.fizzle", limen::stl::string( "script:Portal.fizzle_moved" ) ); // (a cleanser's: DoFizzleEffect's PORTAL_FIZZLE_KILLED)
		b.set( "portal.sounds.enter", limen::stl::string( "script:PortalPlayer.EnterPortal" ) );
		b.set( "portal.sounds.exit", limen::stl::string( "script:PortalPlayer.ExitPortal" ) );
		b.set( "portal.effects.open", limen::stl::string( second ? "portal_2_success" : "portal_1_success" ) );
		b.set( "portal.effects.close", limen::stl::string( second ? "portal_2_close" : "portal_1_close" ) );
	}
	// UTIL_Portal_Color's (portal_util_shared.cpp)
	const pod::Vector4f BLUE = { 64 / 255.0f, 160 / 255.0f, 1.0f, 1.0f }, ORANGE = { 1.0f, 160 / 255.0f, 32 / 255.0f, 1.0f };
	// a picture's part by its pixels (Source's hud texture rects), as 0 to 1; its width over its height
	bool partOf( const limen::stl::string& file, float x, float y, float w, float h, pod::Vector4f& uv, float& aspect ) {
		pod::Image image;
		if ( !ext::valve::loadVtf( image, file ) || image.size.x == 0 || image.size.y == 0 ) return false;
		uv = { x / image.size.x, y / image.size.y, ( x + w ) / image.size.x, ( y + h ) / image.size.y };
		aspect = h > 0.0f ? w / h : 1.0f;
		return true;
	}
}

bool ext::valve::portal::game( const limen::graph::ImportContext& import ) { return import.model && ext::valve::gameOf( import.model->uri ) == "portal"; }

bool ext::valve::portal::describesClass( const limen::stl::string& classname ) {
	return classname == "prop_portal" || classname == "func_noportal_volume" || classname == "func_portal_bumper" || classname == "trigger_portal_cleanser"
		|| classname == "func_portal_detector" || classname == "npc_security_camera" || classname == "point_energy_ball_launcher";
}

bool ext::valve::portal::describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, Builder& b, int flags ) {
	const auto classname = keys.text( "classname" );
	// a portal: a pair by linkage group, the second its orange; its angles face it out of the surface it is on (Source's forward its +z, up its +y)
	if ( classname == "prop_portal" ) {
		const bool second = keys.number( "PortalTwo", 0.0 ) != 0.0;
		b.set( "portal.group", (int32_t) keys.number( "LinkageGroupID", 0.0 ) );
		b.set( "portal.second", second );
		b.set( "portal.open", keys.number( "Activated", 0.0 ) != 0.0 );
		b.set( "portal.settle", 8.0f * impl::sourceToMeters ); // (SetActivatedState's trace into its wall)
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
		// (what it lets through: g_pszPortalNonCleansable, its energy balls among them)
		b.set( "cleanser.spares", limen::stl::vector<limen::stl::string>{ "func_door", "func_door_rotating", "prop_door_rotating", "func_tracktrain", "prop_energy_ball" } );
		b.behavior( "CleanserBehavior" );
		return true;
	}
	// what sends energy balls off (prop_energy_ball.cpp's CEnergyBallLauncher on prop_combine_ball.cpp's spawner): one from its place along its forward at
	// maxspeed, ballcount as it starts, another ballrespawntime after one goes off (0: 4 s; less: none), off by flag 4096; each living BallLifetime (less
	// than 0: ever, eball_infinite_life its look), at least MinLifeAfterPortal out of a portal, ballradius its size
	if ( classname == "point_energy_ball_launcher" ) {
		const float radius = (float) keys.number( "ballradius", 12.0 ) * impl::sourceToMeters, speed = (float) keys.number( "maxspeed", 200.0 ) * impl::sourceToMeters;
		const double respawn = keys.number( "ballrespawntime", 0.0 ), lifetime = keys.number( "BallLifetime", 12.0 );
		b.set( "launcher.what", limen::stl::string( "ent://valve/prop_energy_ball.json" ) );
		b.set( "launcher.speed", speed );
		b.set( "launcher.count", (uint32_t) std::max( 0.0, keys.number( "ballcount", 1.0 ) ) );
		b.set( "launcher.respawn", respawn < 0.0 ? -1.0f : respawn == 0.0 ? 4.0f : (float) respawn );
		b.set( "launcher.on", ( flags & 4096 ) == 0 );
		b.set( "launcher.sound", limen::stl::string( "script:EnergyBall.Launch" ) );
		ext::json::Value given;
		given["explosive.fuse"] = lifetime > 0.0 ? lifetime : 0.0;
		given["explosive.afterPortal"] = keys.number( "MinLifeAfterPortal", 5.0 );
		given["explosive.speed"] = speed;
		given["physics.radius"] = radius;
		given["sprite.size"] = radius * 2.0f;
		if ( lifetime < 0.0 ) given["sprite.image"] = limen::stl::string( "valve://materials/effects/eball_infinite_life.vmt" );
		b.set( "launcher.given", given );
		b.behavior( "LauncherBehavior" );
		return true;
	}
	// a security camera (npc_security_camera.cpp): its model on its own, its lens turned to the player by its aim_yaw and aim_pitch bones (LR_Rot1,
	// UD_Rot1) at 7 degrees a tick within 1500 units; held to its wall until Ragdoll lets it fall; flag 64 starts off
	if ( classname == "npc_security_camera" ) {
		constexpr const char* MODEL = "models/props/security_camera.mdl";
		b.prefab( "ent://animated.json" ).asset( limen::stl::string( "valve://" ) + MODEL );
		b.set( "graph.key", limen::stl::string( "valve://" ) + MODEL );
		b.set( "physics.type", "bounding box" ).set( "physics.mass", 10.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" ).set( "physics.still", true );
		keys.bodied = true;
		b.set( "aim.yaw", limen::stl::string( "LR_Rot1" ) );
		b.set( "aim.pitch", limen::stl::string( "UD_Rot1" ) );
		b.set( "aim.speed", 70.0f );
		b.set( "aim.range", 1500.0f * impl::sourceToMeters );
		b.set( "aim.on", ( flags & 64 ) == 0 );
		b.behavior( "AimBehavior" );
		return true;
	}
	return false;
}
#endif

#if LIMEN_USE_VALVE
void ext::valve::portal::describeGun( Builder& b, const Entity* keys ) {
	const bool first = !keys || keys->number( "CanFirePortal1", 1.0 ) != 0.0, second = !keys || keys->number( "CanFirePortal2", 0.0 ) != 0.0;
	// its shots (weapon_portalgun.cpp's BLAST_SPEED, FirePortal's DoFizzleEffect, Portal.fizzle_invalid_surface)
	for ( const bool orange : { false, true } ) {
		const limen::stl::string name = orange ? "weapon.secondary." : "weapon.primary.";
		if ( !( orange ? second : first ) ) { b.set( name + "kind", limen::stl::string( "none" ) ); continue; }
		b.set( name + "speed", 3000.0f * impl::sourceToMeters );
		b.set( name + "tracer", limen::stl::string( "effect://disk" ) );
		b.set( name + "tracer width", 0.35f );
		b.set( name + "tint", ( orange ? ORANGE : BLUE ) * pod::Vector4f{ 3, 3, 3, 1 } );
		b.set( name + "fizzle", limen::stl::string( orange ? "portal_2_badsurface" : "portal_1_badsurface" ) );
		b.set( name + "stream", limen::stl::string( orange ? "portal_2_projectile_stream" : "portal_1_projectile_stream" ) ); // (fx_portal.cpp's C_PortalBlast)
		b.set( name + "hitWorld", limen::stl::string( "script:Portal.fizzle_invalid_surface" ) );
		b.set( name + "charge.effect", limen::stl::string( orange ? "portal_2_charge" : "portal_1_charge" ) ); // (InputChargePortal1's)
		b.set( name + "animation", limen::stl::string( "fire" ) ); // (FirePortal's ACT_VM_PRIMARYATTACK, either portal's: it has no second)
	}
	// its quick info (hud_quickinfo.cpp): in place of the HUD's own crosshair, its middle (hud_textures.txt's "crosshair", sprites/qi_center's 0 0 40 40,
	// which is empty: Half-Life 2's ring is elsewhere in it), so nothing; the brackets, the first's up left in its colour, the second's down right in
	// its (the first's both when it fires that alone), whole where its portal may go, an outline where not, at their pixels (mod_textures.txt's rects)
	limen::stl::vector<limen::ItemBehavior::Reticle> crosshair;
	crosshair.emplace_back(); // (a piece of nothing tied to no portal: the HUD's own is not drawn)
	constexpr const char* BRACKETS = "valve://materials/sprites/hud/portal_crosshairs.vtf";
	const auto bracket = [&]( float x, bool right, bool valid, uint8_t portal, const pod::Vector4f& color, bool alone ) {
		limen::ItemBehavior::Reticle piece;
		piece.image = BRACKETS;
		if ( !::partOf( BRACKETS, x, 0, 44, 64, piece.uv, piece.aspect ) ) return;
		piece.size = 64.0f;
		piece.at = right ? pod::Vector2f{ 0.15f, -0.17f } : pod::Vector2f{ -0.14f, 0.17f };
		piece.color = { color.x, color.y, color.z, 150 / 255.0f };
		piece.portal = portal;
		piece.when = valid ? 1 : 2;
		piece.alone = alone;
		crosshair.emplace_back( piece );
	};
	// (each tied to the portal it shows; a gun that fires one alone shows it in both, its other bracket `alone`: as its triggers change, as a
	// second gun gives it its other portal, the brackets follow)
	bracket( 98, false, true, 1, BLUE, false ); bracket( 2, false, false, 1, BLUE, false );
	bracket( 146, true, true, 2, ORANGE, false ); bracket( 50, true, false, 2, ORANGE, false );
	bracket( 146, true, true, 1, BLUE, true ); bracket( 50, true, false, 1, BLUE, true );
	bracket( 98, false, true, 2, ORANGE, true ); bracket( 2, false, false, 2, ORANGE, true );
	if ( !crosshair.empty() ) b.set( "item.crosshair", crosshair );
	// its view's lights (c_weapon_portalgun.cpp's StartEffects, DoEffectIdle; SPRITE_SCALE 128, units across): the light in its top, its Body_light,
	// sprites/bluelight or orangelight by the last portal fired; its insides, Inside_effects and Beam_point1..5, sprites/portalgun_effects in the last
	// portal's colour (grey before any), pulsing 3 to 4 units across and 96 to 128 of alpha, a cleanser's flare 50 units across shrinking at 400 a
	// second; its arms' glows, sprites/glow04_noz in orange, flickering
	constexpr float UNIT = 0.0254f;
	limen::stl::vector<ext::valve::Attachment> attachments;
	if ( !ext::valve::mdlAttachments( "valve://models/weapons/v_portalgun.mdl", attachments ) ) return;
	const pod::Vector4f none = { 0, 0, 0, 0 }, white = { 1, 1, 1, 1 }, grey = { 0.5f, 0.5f, 0.5f, 1 };
	limen::stl::vector<limen::ItemBehavior::Glow> glows;
	const auto glow = [&]( const limen::stl::string& at, const char* image, pod::Vector2f size, pod::Vector2f alpha, limen::stl::vector<pod::Vector4f> colors ) -> limen::ItemBehavior::Glow* {
		const auto found = std::find_if( attachments.begin(), attachments.end(), [&]( const auto& a ) { return limen::string::lowercase( a.name ) == limen::string::lowercase( at ) && !a.bone.empty(); } );
		if ( found == attachments.end() ) return nullptr;
		auto& g = glows.emplace_back();
		g.node = found->bone; g.offset = found->position;
		g.image = limen::stl::string( "valve://materials/sprites/" ) + image + ".vmt";
		g.size = size * UNIT; g.alpha = alpha / 255.0f; g.colors = std::move( colors );
		return &g;
	};
	glow( "Body_light", "bluelight", { 0.018f * 128, 0.018f * 128 }, { 128, 128 }, { none, white, none } );
	glow( "Body_light", "orangelight", { 0.018f * 128, 0.018f * 128 }, { 128, 128 }, { none, none, white } );
	if ( auto* inside = glow( "Inside_effects", "portalgun_effects", { 3, 4 }, { 96, 128 }, { grey, BLUE, ORANGE } ) ) { inside->flare = 50.0f * UNIT; inside->fade = 400.0f * UNIT; }
	for ( int i = 1; i <= 5; ++i ) glow( FMT_FORMAT( "Beam_point{}", i ), "portalgun_effects", { 0.04f * 128, 0.04f * 128 }, { 96, 128 }, { grey, BLUE, ORANGE } );
	const pod::Vector4f warm = { 1.0f, 128 / 255.0f, 0.0f, 1.0f };
	for ( int arm = 1; arm <= 3; ++arm ) for ( int i = 1; i <= 2; ++i ) if ( auto* g = glow( FMT_FORMAT( "Arm{}_attach{}", arm, i ), "glow04_noz", { 0.0075f * 128, 0.05f * 128 }, { 10, 24 }, { warm } ) ) g->flicker = true;
	if ( !glows.empty() ) b.set( "item.view.glows", glows );
}
#endif
