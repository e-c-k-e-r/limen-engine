#include <limen/ext/valve/npcs.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/mdl.h>
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <cmath>

#if LIMEN_USE_VALVE
namespace {
	using Builder = limen::description::Builder;
	using Regard = limen::npc::Relation;
	const float UNITS = impl::sourceToMeters;
	// Half-Life 2's and Portal's default relationships (hl2_gamerules.cpp's InitDefaultAIRelationships, portal_gamerules.cpp's alike), for the
	// classes its NPCs so far are: what they say beyond a class liking its own and minding none else
	struct Rule { const char* from; const char* to; limen::npc::Disposition disposition; };
	const Rule RULES[] = {
		{ "combine", "player", limen::npc::HATE }, { "combine", "player_ally", limen::npc::HATE }, { "combine", "player_ally_vital", limen::npc::HATE },
		{ "combine", "citizen_rebel", limen::npc::HATE },
		{ "military", "player", limen::npc::HATE }, { "military", "citizen_rebel", limen::npc::HATE },
		{ "player", "combine", limen::npc::HATE }, { "player", "military", limen::npc::HATE }, { "player", "bullseye", limen::npc::HATE },
		{ "player", "citizen_rebel", limen::npc::LIKE }, { "player", "citizen_passive", limen::npc::LIKE }, { "player", "player_ally", limen::npc::LIKE },
		{ "player", "player_ally_vital", limen::npc::LIKE },
		{ "citizen_rebel", "combine", limen::npc::HATE }, { "citizen_rebel", "military", limen::npc::HATE }, { "citizen_rebel", "player", limen::npc::LIKE },
		{ "player_ally", "combine", limen::npc::HATE }, { "player_ally", "military", limen::npc::HATE }, { "player_ally", "player", limen::npc::LIKE },
		{ "player_ally_vital", "combine", limen::npc::HATE }, { "player_ally_vital", "military", limen::npc::HATE }, { "player_ally_vital", "player", limen::npc::LIKE },
	};
	static limen::init::Registration valveFactions( []{
		for ( const auto& rule : ::RULES ) limen::npc::relate( rule.from, rule.to, Regard{ rule.disposition, 0 } );
	}, []{
		for ( const auto& rule : ::RULES ) limen::npc::forget( rule.from );
	} );
	limen::npc::Relation hates( int32_t priority = 0 ) { return { limen::npc::HATE, priority }; }
	limen::NpcBehavior::Cone cone( float degrees, float units, uint8_t level = 3, float height = 0.0f ) {
		limen::NpcBehavior::Cone c; c.angle = degrees; c.range = units * UNITS; c.level = level; c.height = height;
		return c;
	}
}

void ext::valve::turretOpens( Builder& b, const limen::stl::string& act, const limen::stl::string& script ) {
	b.set( "deploy.activities.open", act + "_OPEN" ).set( "deploy.activities.openIdle", act + "_OPEN_IDLE" ).set( "deploy.activities.close", act + "_CLOSE" ).set( "deploy.activities.closedIdle", act + "_CLOSED_IDLE" );
	b.set( "deploy.sounds.open", script + ".Deploy" ).set( "deploy.sounds.close", script + ".Retire" );
}
void ext::valve::npcModel( Builder& b, const limen::stl::string& model, const limen::stl::string& eye, const limen::stl::vector<limen::stl::string>& muzzles,
	const limen::stl::string& yaw, const limen::stl::string& pitch, const limen::stl::string& gun, int32_t skins, const limen::stl::vector<limen::stl::string>& named,
	const limen::stl::string& rest ) {
	const auto file = "valve://" + model;
	b.prefab( "ent://animated.json" ).asset( file );
	b.behavior( "ActorBehavior" ).behavior( "NpcBehavior" ).behavior( "AnimatedBehavior" );
	// its clips: its sequences tagged with an activity, by activity
	limen::stl::vector<ext::valve::Sequence> sequences;
	limen::stl::vector<limen::stl::string> clips;
	if ( ext::valve::mdlSequences( file, sequences ) ) {
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> activities;
		for ( const auto& s : sequences ) {
			const bool asked = std::any_of( named.begin(), named.end(), [&]( const auto& n ) { return limen::string::lowercase( n ) == limen::string::lowercase( s.name ); } );
			if ( !s.activity.empty() ) activities[s.activity].emplace_back( s.name );
			if ( !s.activity.empty() || asked ) clips.emplace_back( s.name );
		}
		if ( !activities.empty() ) b.set( "npc.activities", activities );
		if ( !clips.empty() ) b.set( "graph.valve.sequences", clips );
	}
	// its skins, each a mesh of its own beside the first (Portal's turret's dead one, the rocket turret's lock); keyed by what shapes its model:
	// NPCs of a class share one
	limen::stl::string shapes = ext::valve::mdlVariant( model, 0, 0 );
	for ( const auto& clip : clips ) shapes += "#" + clip;
	limen::stl::vector<limen::stl::string> meshes;
	limen::stl::vector<int32_t> more;
	for ( int32_t skin = 0; skin < std::max( 1, skins ); ++skin ) {
		meshes.emplace_back( ext::valve::mdlVariant( model, 0, skin ) );
		if ( skin > 0 ) { more.emplace_back( skin ); shapes += FMT_FORMAT( "#skin{}", skin ); }
	}
	b.set( "graph.key", shapes );
	if ( !more.empty() ) b.set( "graph.valve.skins", more );
	b.set( "animated.skins", meshes );
	// its eye and muzzles: its attachments, on their bones
	limen::stl::vector<ext::valve::Attachment> attachments;
	if ( ext::valve::mdlAttachments( file, attachments ) ) {
		const auto placeOf = [&]( const limen::stl::string& name, limen::NpcBehavior::Place& out ) {
			for ( const auto& a : attachments ) if ( limen::string::lowercase( a.name ) == limen::string::lowercase( name ) && !a.bone.empty() ) { out.node = a.bone; out.offset = a.position; return true; }
			return false;
		};
		limen::NpcBehavior::Place place;
		if ( !eye.empty() && placeOf( eye, place ) ) b.set( "npc.eye", place );
		// where its aim faces unturned: its attachment's way (a rocket turret's gun faces aside)
		for ( const auto& a : attachments ) if ( !rest.empty() && limen::string::lowercase( a.name ) == limen::string::lowercase( rest ) ) b.set( "npc.aim.rest", limen::NpcBehavior::anglesOf( a.way ) );
		limen::stl::vector<limen::NpcBehavior::Place> places;
		for ( const auto& muzzle : muzzles ) if ( placeOf( muzzle, place ) ) places.emplace_back( place );
		if ( !places.empty() ) b.set( "npc.muzzles", places );
	}
	if ( !yaw.empty() ) b.set( "npc.aim.yaw", yaw );
	if ( !pitch.empty() ) b.set( "npc.aim.pitch", pitch );
	if ( !gun.empty() ) {
		b.behavior( "InventoryBehavior" );
		b.set( "inventory.items", limen::stl::vector<limen::stl::string>{ FMT_FORMAT( "valve-item://gun/{}.json", gun ) } );
		b.set( "inventory.held", (int32_t) 0 );
		b.set( "inventory.takes", false );
	}
}

bool ext::valve::describesNpc( const limen::stl::string& classname ) {
	return classname == "npc_turret_floor" || classname == "npc_turret_ceiling" || classname == "npc_bullseye" || classname == "ai_relationship"
		|| classname == "npc_metropolice" || classname == "npc_combine_s";
}
namespace {
	// what an NPC plays by what it holds (Half-Life 2's weapons' acttables: weapon_pistol.cpp's, weapon_smg1.cpp's...): its activity for each of
	// idle, idle angry, walk, run, attack; none: the base one
	struct Translated { const char* weapon; const char* idle; const char* angry; const char* walk; const char* run; const char* attack; };
	const Translated TRANSLATED[] = {
		{ "weapon_pistol", "ACT_IDLE_PISTOL", "ACT_IDLE_ANGRY_PISTOL", "ACT_WALK_PISTOL", "ACT_RUN_PISTOL", "ACT_RANGE_ATTACK_PISTOL" },
		{ "weapon_smg1", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SMG1", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_SMG1" },
		{ "weapon_ar2", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SMG1", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_AR2" },
		{ "weapon_shotgun", "ACT_IDLE_SMG1", "ACT_IDLE_ANGRY_SHOTGUN", "ACT_WALK_RIFLE", "ACT_RUN_RIFLE", "ACT_RANGE_ATTACK_SHOTGUN" },
		{ "weapon_stunstick", nullptr, "ACT_IDLE_ANGRY_MELEE", nullptr, nullptr, "ACT_MELEE_ATTACK_SWING" }, // (a club: it fights from as near as it swings)
	};
	// a walking soldier of Half-Life 2's (npc_metropolice.cpp, npc_combine_s.cpp over ai_basenpc.cpp): its model, its body (the Human hull, 13 by
	// 72 units, simulated), its weapon in hand (`additionalequipment`) shown on its right hand, what it plays by that weapon (only those of its
	// sequences read), it sees 2048 units 130 degrees about it, hears, fights from its weapon's reach closing in, hunts what it lost, looks into what
	// it heard, keeps its post
	void walker( Builder& b, ext::valve::Entity& keys, const limen::stl::string& model, float health, float walk, float run ) {
		const auto file = "valve://" + model;
		limen::stl::string weapon = limen::string::lowercase( keys.text( "additionalequipment" ) );
		if ( weapon == "0" || weapon == "none" ) weapon.clear();
		ext::valve::npcModel( b, model, "eyes", { "anim_attachment_RH" }, "", "", "" );
		// its activities by its weapon, as its model has them; its clips those alone (a whole animation set read for each kind is slow)
		limen::stl::vector<ext::valve::Sequence> sequences;
		ext::valve::mdlSequences( file, sequences );
		const auto has = [&]( const limen::stl::string& activity ) { return std::any_of( sequences.begin(), sequences.end(), [&]( const auto& s ) { return s.activity == activity; } ); };
		const Translated* table = nullptr;
		for ( const auto& t : ::TRANSLATED ) if ( weapon == t.weapon ) table = &t;
		const auto pick = [&]( const char* translated, const char* base ) -> limen::stl::string { return translated && has( translated ) ? translated : base; };
		const limen::stl::string idle = pick( table ? table->idle : nullptr, "ACT_IDLE" ), angry = pick( table ? table->angry : nullptr, "ACT_IDLE_ANGRY" );
		const limen::stl::string walking = pick( table ? table->walk : nullptr, "ACT_WALK" ), running = pick( table ? table->run : nullptr, "ACT_RUN" );
		const limen::stl::string attack = pick( table ? table->attack : nullptr, "ACT_RANGE_ATTACK1" );
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> activities;
		limen::stl::vector<limen::stl::string> clips;
		limen::stl::string shapes = ext::valve::mdlVariant( model, 0, 0 );
		for ( const auto& s : sequences ) for ( const auto& wanted : { idle, angry, walking, running, attack } ) if ( s.activity == wanted ) {
			activities[s.activity].emplace_back( s.name );
			clips.emplace_back( s.name );
			shapes += "#" + s.name;
		}
		b.set( "npc.activities", activities ).set( "graph.valve.sequences", clips ).set( "graph.key", shapes ).set( "graph.renderer.skinned", true );
		b.set( "npc.move.motor", limen::stl::string( "body" ) ).set( "npc.move.walk", walk ).set( "npc.move.run", run ).set( "npc.move.turn", 360.0f );
		b.set( "npc.move.standing", idle ).set( "npc.move.wary", angry ).set( "npc.move.walking", walking ).set( "npc.move.running", running );
		b.set( "physics.type", limen::stl::string( "capsule" ) ).set( "physics.radius", 13.0f * UNITS ).set( "physics.height", ( 72.0f - 26.0f ) * UNITS );
		b.set( "physics.offset", pod::Vector3f{ 0, 36.0f * UNITS, 0 } ).set( "physics.mass", 80.0f ).set( "physics.inertia", false ).set( "physics.friction", 0.9f );
		b.set( "physics.category", limen::stl::string( "npc" ) ).set( "physics.mask", limen::stl::string( "npc" ) );
		keys.bodied = true;
		b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "PatrolBehavior" ).behavior( "HealthBehavior" );
		b.set( "health.health", (float) keys.number( "health", health ) ).set( "health.death.ragdoll", true ).set( "health.death.solid", false );
		b.set( "actor.faction", limen::stl::string( "combine" ) ).set( "actor.class", keys.text( "classname" ) );
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ ::cone( 130.0f, 2048.0f ) } );
		b.set( "npc.hearing.reach", 1.0f );
		b.set( "npc.aim.yaw limits", pod::Vector2f{ -45, 45 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.cone", 15.0f );
		// (its aim bends its body by the pose parameters its sequences' aim layers are weighed by: Source's yaw turns left)
		b.set( "npc.aim.parameters.yaw", limen::stl::string( "aim_yaw" ) ).set( "npc.aim.parameters.pitch", limen::stl::string( "aim_pitch" ) ).set( "npc.aim.parameters.ways", pod::Vector2f{ -1, 1 } );
		b.set( "attack.reach", 1024.0f * UNITS ).set( "attack.lost", 1.5f ).set( "attack.grace.player", 0.3f ).set( "attack.grace.other", 0.2f );
		b.set( "attack.fire.burst", 4u ).set( "attack.fire.pause", 0.8f );
		if ( has( attack ) ) b.set( "attack.activities", limen::stl::vector<limen::stl::string>{ attack } );
		b.set( "search.time", 8.0f ).set( "patrol.idle", limen::stl::string( "post" ) );
		if ( !weapon.empty() ) {
			b.behavior( "InventoryBehavior" );
			b.set( "inventory.items", limen::stl::vector<limen::stl::string>{ FMT_FORMAT( "valve-item://{}.json", weapon ) } );
			b.set( "inventory.held", (int32_t) 0 ).set( "inventory.takes", false ).set( "inventory.hand", limen::stl::string( "ValveBiped.Bip01_R_Hand" ) );
		}
	}
}
bool ext::valve::describeNpc( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, Builder& b, int flags ) {
	const auto classname = keys.text( "classname" );
	// a rule of how some regard others (ai_relationship.cpp): subject, target (names or classes; !player), disposition 1 hate 2 fear 3 like 4
	// neutral, rank, radius (0 any), StartActive, Reciprocal
	// Half-Life 2's metrocop (sk_metropolice_health 40) and the Combine soldier (sk_combine_s_health 50; its model the map's)
	if ( classname == "npc_metropolice" ) { ::walker( b, keys, "models/police.mdl", 40.0f, 1.9f, 4.6f ); return true; }
	if ( classname == "npc_combine_s" ) {
		auto model = limen::string::lowercase( keys.text( "model" ) );
		for ( auto& c : model ) if ( c == '\\' ) c = '/';
		::walker( b, keys, model.empty() ? limen::stl::string( "models/combine_soldier.mdl" ) : model, 50.0f, 1.9f, 4.6f );
		return true;
	}
	if ( classname == "ai_relationship" ) {
		static const char* const DISPOSITIONS[] = { "neutral", "hate", "fear", "like", "neutral" };
		const int disposition = std::clamp( (int) keys.number( "disposition", 1.0 ), 0, 4 );
		b.behavior( "RelationshipBehavior" );
		b.set( "relationship.subject", keys.text( "subject" ) ).set( "relationship.target", keys.text( "target" ) );
		b.set( "relationship.disposition", limen::stl::string( DISPOSITIONS[disposition] ) );
		b.set( "relationship.priority", (int32_t) keys.number( "rank", 0.0 ) );
		b.set( "relationship.radius", (float) keys.number( "radius", 0.0 ) * UNITS );
		b.set( "relationship.active", keys.number( "StartActive", 0.0 ) != 0.0 );
		b.set( "relationship.reciprocal", keys.number( "Reciprocal", 0.0 ) != 0.0 );
		return true;
	}
	// an invisible target NPCs may be told to shoot at (npc_bullseye.cpp): health (sk_bullseye_health 35), a 32 unit box unless flag 65536 (not
	// solid); its class is regarded by none unless a relationship says so (the player hates it)
	if ( classname == "npc_bullseye" ) {
		b.behavior( "ActorBehavior" ).behavior( "HealthBehavior" );
		b.set( "actor.faction", limen::stl::string( "bullseye" ) ).set( "actor.class", classname ).set( "actor.eye", pod::Vector3f{} );
		b.set( "health.health", (float) keys.number( "health", 35.0 ) );
		if ( !( flags & 65536 ) ) {
			keys.bodied = true;
			pod::AABB box; box.min = { -16, -16, -16 }; box.max = { 16, 16, 16 }; // (in its units: boxed converts)
			ext::valve::boxed( b, box );
			b.set( "physics.mass", 0.0f ).set( "physics.category", limen::stl::string( "npc" ) );
		}
		return true;
	}
	// Half-Life 2's floor turret (npc_turret_floor.cpp): closed until it sees one it hates within 1200 units in a 133 degree cone about its body,
	// it opens, waits half a second for the player, fires 10 pistol rounds a second while its gun is within 10 degrees of it, searches 5 seconds
	// (2: flag 128) sweeping and pinging, closes. Knocked over (60 degrees) it fires wildly for 2 to 2.5 s, then dies. A citizen's (flag 512) is
	// the player's ally and does not fire as it falls; 64 starts off, 256 is out of ammo
	if ( classname == "npc_turret_floor" ) {
		const bool citizen = flags & 512;
		ext::valve::npcModel( b, citizen ? "models/combine_turrets/citizen_turret.mdl" : "models/combine_turrets/floor_turret.mdl", "eyes", { "eyes" }, "Leftright", "Gun", "npc_turret_floor", citizen ? 5 : 1 );
		b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "DeployBehavior" ).behavior( "ToppleBehavior" ).behavior( "PatrolBehavior" );
		b.set( "npc.aim.spares", false ); // (a turret fires through its own: no friend check of its own in Source)
		b.set( "physics.type", "bounding box" ).set( "physics.mass", 30.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" );
		keys.bodied = true;
		b.set( "actor.faction", limen::stl::string( citizen ? "player_ally" : "combine" ) ).set( "actor.class", classname );
		b.set( "npc.on", ( flags & 64 ) == 0 );
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ ::cone( 132.8f, 1200.0f ) } );
		b.set( "npc.sight.portals", false );
		b.set( "npc.sight.pitch", 28.0f ).set( "npc.sight.near", 64.0f * UNITS );
		b.set( "npc.aim.speed", 120.0f ).set( "npc.aim.yaw limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -15, 15 } );
		b.set( "npc.aim.sweep", pod::Vector2f{ 60, 15 } ).set( "npc.aim.sweep rate", pod::Vector2f{ 2, 1 } );
		b.set( "npc.upset", 60.0f );
		b.set( "npc.upright.turn", 25.0f ).set( "npc.upright.fastest", 300.0f * UNITS ).set( "npc.upright.spin", 90.0f );
		b.set( "npc.death.sound", limen::stl::string( "script:NPC_FloorTurret.Die" ) );
		b.set( "attack.suppress", 2.0f ).set( "attack.activities", limen::stl::vector<limen::stl::string>{ "ACT_FLOOR_TURRET_FIRE" } );
		if ( flags & 256 ) b.set( "attack.empty", true );
		b.set( "attack.sounds.alert", limen::stl::string( "script:NPC_FloorTurret.Alert" ) ).set( "attack.sounds.dry", limen::stl::string( "script:NPC_FloorTurret.DryFire" ) );
		b.set( "search.time", ( flags & 128 ) ? 2.0f : 5.0f ).set( "search.ping", 1.0f ).set( "search.sounds.ping", limen::stl::string( "script:NPC_FloorTurret.Ping" ) );
		ext::valve::turretOpens( b, "ACT_FLOOR_TURRET", "script:NPC_FloorTurret" );
		b.set( "topple.fires", !citizen ).set( "topple.sounds.alarm", limen::stl::string( "script:NPC_FloorTurret.Alarm" ) );
		b.set( "patrol.idle", limen::stl::string( "ahead" ) );
		return true;
	}
	// Half-Life 2's ceiling turret (npc_turret_ceiling.cpp): a 180 degree cone down out of the ceiling, 1500 units; 10 AR2 rounds a second; 1000
	// health (a tenth taken while closed); flags 64 starts off, 128 never closes, 256 out of ammo
	if ( classname == "npc_turret_ceiling" ) {
		ext::valve::npcModel( b, "models/combine_turrets/ceiling_turret.mdl", "eyes", { "eyes" }, "LeftRight", "UpDown", "npc_turret_ceiling" );
		b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "DeployBehavior" ).behavior( "PatrolBehavior" ).behavior( "HealthBehavior" );
		b.set( "npc.aim.spares", false ); // (a turret fires through its own: no friend check of its own in Source)
		b.set( "physics.type", "bounding box" ).set( "physics.mass", 0.0f ).set( "physics.category", "static" );
		keys.bodied = true;
		b.set( "actor.faction", limen::stl::string( "combine" ) ).set( "actor.class", classname );
		b.set( "health.health", 1000.0f );
		b.set( "npc.on", ( flags & 64 ) == 0 );
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ ::cone( 180.0f, 1500.0f ) } );
		b.set( "npc.sight.portals", false );
		b.set( "npc.aim.speed", 240.0f ).set( "npc.aim.yaw limits", pod::Vector2f{ -180, 180 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -90, 90 } );
		b.set( "npc.aim.sweep", pod::Vector2f{ 45, 15 } ).set( "npc.aim.sweep rate", pod::Vector2f{ 2, 1 } );
		b.set( "npc.death.sound", limen::stl::string( "script:NPC_CeilingTurret.Die" ) );
		b.set( "attack.suppress", 2.0f ).set( "attack.activities", limen::stl::vector<limen::stl::string>{ "ACT_CEILING_TURRET_FIRE" } );
		if ( flags & 256 ) b.set( "attack.empty", true );
		b.set( "attack.sounds.alert", limen::stl::string( "script:NPC_CeilingTurret.Alert" ) );
		b.set( "search.time", ( flags & 128 ) ? 1.0e9f : 5.0f ).set( "search.ping", 1.0f ).set( "search.sounds.ping", limen::stl::string( "script:NPC_CeilingTurret.Ping" ) );
		ext::valve::turretOpens( b, "ACT_CEILING_TURRET", "script:NPC_CeilingTurret" );
		b.set( "patrol.idle", limen::stl::string( "ahead" ) );
		return true;
	}
	(void) import; (void) node; (void) bounds;
	return false;
}
#endif
