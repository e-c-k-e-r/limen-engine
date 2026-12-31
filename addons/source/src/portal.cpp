// Portal's own entities as the engine's, following its server's prop_portal.cpp, func_noportal_volume.cpp, func_portal_bumper.cpp,
// trigger_portal_cleanser.cpp, func_portal_detector.cpp; metres, seconds
#include <limen/ext/valve/npcs.h>
#include <limen/engine/npc/behavior.h>
#include <limen/utils/io/fmt.h>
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

limen::stl::string ext::valve::portal::modelOf( const limen::stl::string& classname ) {
	return classname == "prop_portal_stats_display" ? "models/props/round_elevator_body.mdl" : ""; // (prop_portal_stats_display.cpp's PORTAL_STATS_DISPLAY_MODEL_NAME)
}

bool ext::valve::portal::describesClass( const limen::stl::string& classname ) {
	return classname == "worldspawn" || classname == "prop_portal" || classname == "func_noportal_volume" || classname == "func_portal_bumper" || classname == "trigger_portal_cleanser"
		|| classname == "func_portal_detector" || classname == "npc_security_camera" || classname == "npc_portal_turret_floor" || classname == "npc_rocket_turret" || classname == "point_energy_ball_launcher";
}

bool ext::valve::portal::describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, Builder& b, int flags ) {
	const auto classname = keys.text( "classname" );
	// its rules for the player (portal_player.cpp, and its skill: Portal has no difficulty, so the convar's default, 1): unhurt a second it heals a
	// point a tick (66 a second), a hurt keeps its view dim red ({64,0,0,64}) the while, and it takes half of a hurt but a fall's, a crush's, a poison's
	// (hl2_gamerules.cpp's AdjustPlayerDamageTaken, sk_dmg_take_scale1)
	if ( classname == "worldspawn" ) {
		if ( !ext::valve::portal::game( import ) ) return false;
		b.behavior( "PlayerRulesBehavior" );
		b.set( "life.heal.wait", 1.0f ).set( "life.heal.rate", 66.0f );
		b.set( "life.hurt.color", pod::Vector4f{ 64.0f / 255.0f, 0.0f, 0.0f, 64.0f / 255.0f } ).set( "life.hurt.least", 1.0f ).set( "life.hurt.seconds", 1.0f );
		limen::stl::unordered_map<limen::stl::string, float> takes;
		for ( const char* kind : { "bullet", "slash", "burn", "blast", "club", "shock", "energy", "radiation", "acid", "pierce", "cold", "psi", "emp" } ) takes[kind] = 0.5f;
		b.set( "health.takes", takes );
		ext::valve::playerMovement( b, true );
		return false; // (the world is the importer's)
	}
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
	// where no portal may be put while it is active (flag 1: inactive at first); its box a body that meets nothing. A bumper's moves a portal off
	// it once and refuses none
	if ( classname == "func_noportal_volume" || classname == "func_portal_bumper" ) {
		b.set( "noPortal.active", ( flags & 1 ) == 0 );
		if ( classname == "func_portal_bumper" ) b.set( "noPortal.bumps", true );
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
		b.set( "cleanser.box", limen::stl::string( "box" ) ); // (trigger_portal_cleanser.cpp: a cube is told apart by its name)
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
	// a security camera (npc_security_camera.cpp): it watches the player everywhere within 1500 units (through portals too), its lens turned by
	// its bones (LR_Rot1, UD_Rot1) at 7 degrees a tick, keeping to where it lost it half a second; idle it holds still (Portal's never moves: its
	// UpdateFacing is commented out); held to its wall until Ragdoll lets it fall; flag 64 starts off
	if ( classname == "npc_security_camera" ) {
		ext::valve::npcModel( b, "models/props/security_camera.mdl", "light", {}, "LR_Rot1", "UD_Rot1", "" );
		b.behavior( "AlarmBehavior" ).behavior( "PatrolBehavior" );
		b.set( "physics.type", "bounding box" ).set( "physics.mass", 10.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" ).set( "physics.still", true );
		keys.bodied = true;
		b.set( "actor.faction", limen::stl::string( "combine" ) ).set( "actor.class", classname );
		b.set( "npc.on", ( flags & 64 ) == 0 );
		limen::NpcBehavior::Cone all; all.angle = 360.0f; all.range = 1500.0f * impl::sourceToMeters;
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ all } );
		b.set( "npc.aim.speed", 70.0f ).set( "npc.aim.yaw limits", pod::Vector2f{ -180, 180 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -90, 90 } );
		b.set( "alarm.hold", 0.5f ).set( "patrol.idle", limen::stl::string( "hold" ) ).set( "npc.falls", true );
		// its eye: a glow on its lens while it is on (EyeOn: sprites/glow1, kRenderWorldGlow, red at 128, scale 0.3), out as it dies
		b.set( "npc.glow.image", limen::stl::string( "valve://materials/sprites/glow1.vmt" ) ).set( "npc.glow.size", 0.0f ).set( "npc.glow.texel", 0.3f * impl::sourceToMeters );
		b.set( "npc.glow.color", pod::Vector4f{ 1, 0, 0, 128.0f / 255.0f } );
		return true;
	}
	// a floor turret (npc_portal_turret_floor.cpp over Half-Life 2's): closed until it sees one it hates within 1500 units in a 133 degree cone
	// about its body, through portals too; it opens, waits (its distance's share of 1500 units, squared, times 2.5 s), fires two bullets a tenth of
	// a second from a pair of its four barrels in turn while its eye is within 10 degrees of it, fires on where it lost it 2 s, searches 5 s (2:
	// flag 128) sweeping 20 degrees each way, closes. Knocked over 60 degrees or into water: fires wildly 2 to 2.5 s, then dies (skin 1). Held it
	// only clicks. It says what it comes to (npc_sounds_turret_portal.txt's lines). 64 starts off, 256 is out of ammo
	if ( classname == "npc_portal_turret_floor" ) {
		ext::valve::npcModel( b, "models/props/turret_01.mdl", "eyes", { "LFT_Gun1_Muzzle", "RT_Gun1_Muzzle", "LFT_Gun2_Muzzle", "RT_Gun2_Muzzle" }, "Aim_LR", "Aim_UD", "npc_portal_turret_floor", 2 );
		b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "DeployBehavior" ).behavior( "ToppleBehavior" ).behavior( "PatrolBehavior" );
		b.set( "npc.aim.spares", false ); // (a turret fires through its own: no friend check of its own in Source)
		b.set( "physics.type", "hull" ).set( "physics.mass", 30.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" ); // (its .phy: on its legs, it tips)
		keys.bodied = true;
		b.set( "holdable", true ); keys.holdable = true; // (npc_turret_floor.h's Use: PickupObject, its mass and size not limited)
		b.set( "carried.upright", true ); // (taken not upright, it is carried upright: its HasPreferredCarryAnglesForPlayer)
		b.set( "actor.faction", limen::stl::string( "combine" ) ).set( "actor.class", classname );
		b.set( "npc.on", ( flags & 64 ) == 0 );
		limen::NpcBehavior::Cone cone; cone.angle = 132.8f; cone.range = 1500.0f * impl::sourceToMeters;
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ cone } );
		b.set( "npc.sight.pitch", 28.0f ).set( "npc.sight.near", 64.0f * impl::sourceToMeters );
		// (UpdateFacing: two thirds of the way a think, 0.05 s, at most 18 degrees of it: 240 a second)
		b.set( "npc.aim.speed", 240.0f ).set( "npc.aim.follow", 13.33f ).set( "npc.aim.yaw limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -15, 15 } );
		b.set( "npc.aim.sweep", pod::Vector2f{ 20, 20 } ).set( "npc.aim.sweep rate", pod::Vector2f{ 2.5f, 1.5f } );
		b.set( "npc.upset", 60.0f ).set( "npc.drowns", true );
		b.set( "npc.upright.turn", 25.0f ).set( "npc.upright.fastest", 100.0f * impl::sourceToMeters ).set( "npc.upright.spin", 30.0f );
		b.set( "npc.death.skin", (int32_t) 1 ).set( "npc.death.sound", limen::stl::string( "script:NPC_FloorTurret.Die" ) );
		b.set( "attack.grace.player", 0.0f ).set( "attack.grace.far", 2.5f ).set( "attack.suppress", 2.0f );
		b.set( "attack.activities", limen::stl::vector<limen::stl::string>{ "ACT_FLOOR_TURRET_FIRE", "ACT_FLOOR_TURRET_FIRE2" } );
		if ( flags & 256 ) b.set( "attack.empty", true );
		// (no alarm or alert: m_bNoAlarmSounds)
		b.set( "search.time", ( flags & 128 ) ? 2.0f : 5.0f ).set( "search.ping", 1.0f ).set( "search.sounds.ping", limen::stl::string( "script:NPC_FloorTurret.Ping" ) );
		ext::valve::turretOpens( b, "ACT_FLOOR_TURRET", "script:NPC_FloorTurret" );
		b.set( "topple.clicks", true );
		b.set( "patrol.idle", limen::stl::string( "ahead" ) );
		limen::stl::unordered_map<limen::stl::string, limen::NpcBehavior::Line> lines;
		const auto line = [&]( const char* event, const char* sound, float quiet ) { limen::NpcBehavior::Line said; said.sounds = { FMT_FORMAT( "script:NPC_FloorTurret.{}", sound ) }; said.quiet = quiet; lines[event] = said; };
		line( "search", "TalkSearch", 1.75f ); line( "autosearch", "TalkAutosearch", 1.75f ); line( "deploy", "TalkDeploy", 1.75f ); line( "active", "TalkActive", 2.5f );
		line( "retire", "TalkRetire", 3.5f ); line( "tipped", "TalkTipped", 1.15f ); line( "disabled", "TalkDisabled", 0.0f ); line( "pickup", "TalkPickup", 2.25f );
		line( "dissolved", "TalkDissolved", 0.0f ); // (an energy ball's: heard as it goes)
		b.set( "npc.lines", lines );
		// its laser (c_npc_portal_turret_floor.cpp): from its `light` along its eyes' way, red, three quarters of a unit across
		limen::NpcBehavior::Place light; light.node = "Base";
		{ limen::stl::vector<ext::valve::Attachment> attachments; if ( ext::valve::mdlAttachments( "valve://models/props/turret_01.mdl", attachments ) ) for ( const auto& a : attachments ) if ( a.name == "light" ) { light.node = a.bone; light.offset = a.position; } }
		b.set( "npc.beam.image", limen::stl::string( "valve://materials/effects/redlaser1.vmt" ) ).set( "npc.beam.width", 0.75f * impl::sourceToMeters );
		b.set( "npc.beam.color", pod::Vector4f{ 1.0f, 32.0f / 255.0f, 32.0f / 255.0f, 1.0f } ).set( "npc.beam.from", light ).set( "npc.beam.range", 8192.0f * impl::sourceToMeters );
		return true;
	}
	// a rocket turret (npc_rocket_turret.cpp): it follows the player wherever it can see it (through portals too, 8192 units), easing 5 % of the
	// way a twentieth of a second; locks on 2 s (beeps, skin 1, then skin 2), fires a rocket at 550 units a second along where it faces, 4 s
	// between; jitters a few degrees while it cannot see. Enable opens it ("open"), Disable closes it; flag 1 starts off
	if ( classname == "npc_rocket_turret" ) {
		ext::valve::npcModel( b, "models/props_bts/rocket_sentry.mdl", "barrel", { "barrel" }, "Rot_LR", "Rot_UD", "npc_rocket_turret", 3, { "open", "close", "inactive", "load", "fire" }, "barrel" );
		b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "DeployBehavior" ).behavior( "PatrolBehavior" );
		b.set( "npc.aim.spares", false ); // (a turret fires through its own: no friend check of its own in Source)
		b.set( "physics.type", "bounding box" ).set( "physics.mass", 0.0f ).set( "physics.category", "static" );
		keys.bodied = true;
		b.set( "actor.faction", limen::stl::string( "combine" ) ).set( "actor.class", classname );
		b.set( "npc.on", ( flags & 1 ) == 0 );
		limen::NpcBehavior::Cone all; all.angle = 360.0f; all.range = 8192.0f * impl::sourceToMeters;
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ all } );
		b.set( "npc.memory.reaction", 0.0f ).set( "npc.memory.alerted", 0.0f );
		b.set( "npc.aim.speed", 0.0f ).set( "npc.aim.follow", 1.0f ).set( "npc.aim.yaw limits", pod::Vector2f{ -180, 180 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -90, 40 } );
		b.set( "npc.aim.cone", 3.0f ).set( "npc.aim.sweep", pod::Vector2f{ 15, 30 } ).set( "npc.aim.sweep rate", pod::Vector2f{ 0.3f, 0.2f } );
		b.set( "attack.grace.player", 0.0f ).set( "attack.grace.other", 0.0f );
		b.set( "attack.activities", limen::stl::vector<limen::stl::string>{ "fire" } );
		b.set( "attack.fire.burst", 1u ).set( "attack.fire.lock", 2.0f ).set( "attack.fire.cooldown", 4.0f );
		b.set( "attack.fire.lockSound", limen::stl::string( "script:NPC_RocketTurret.LockingBeep" ) ).set( "attack.fire.lockedSound", limen::stl::string( "script:NPC_FloorTurret.LockedBeep" ) );
		b.set( "attack.fire.lockSkin", (int32_t) 1 ).set( "attack.fire.lockedSkin", (int32_t) 2 );
		b.set( "search.time", 1.0e9f ); // (it looks on where it lost it: it closes only as it is told off)
		b.set( "deploy.activities.open", limen::stl::string( "open" ) ).set( "deploy.activities.openIdle", limen::stl::string( "ACT_ROCKET_SENTRY_IDLE" ) );
		b.set( "deploy.activities.close", limen::stl::string( "close" ) ).set( "deploy.activities.closedIdle", limen::stl::string( "inactive" ) );
		b.set( "patrol.idle", limen::stl::string( "ahead" ) );
		// its laser: blue, from its barrel
		limen::NpcBehavior::Place barrel; barrel.node = "Rot_UD";
		{ limen::stl::vector<ext::valve::Attachment> attachments; if ( ext::valve::mdlAttachments( "valve://models/props_bts/rocket_sentry.mdl", attachments ) ) for ( const auto& a : attachments ) if ( a.name == "barrel" ) { barrel.node = a.bone; barrel.offset = a.position; } }
		b.set( "npc.beam.image", limen::stl::string( "valve://materials/effects/bluelaser1.vmt" ) ).set( "npc.beam.width", 1.0f * impl::sourceToMeters );
		b.set( "npc.beam.color", pod::Vector4f{ 100.0f / 255.0f, 100.0f / 255.0f, 1.0f, 1.0f } ).set( "npc.beam.from", barrel ).set( "npc.beam.range", 8192.0f * impl::sourceToMeters );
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
