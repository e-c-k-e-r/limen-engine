#include <limen/ext/valve/npcs.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/io/file.h>
#include <mutex>
#include <limen/ext/valve/items.h>
#include <limen/ext/valve/sentences.h>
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
		// zombies hate all that lives, and are hated (feared by those that do not fight)
		{ "zombie", "player", limen::npc::HATE }, { "zombie", "combine", limen::npc::HATE }, { "zombie", "citizen_passive", limen::npc::HATE }, { "zombie", "citizen_rebel", limen::npc::HATE },
		{ "zombie", "player_ally", limen::npc::HATE }, { "zombie", "player_ally_vital", limen::npc::HATE }, { "player", "zombie", limen::npc::HATE }, { "combine", "zombie", limen::npc::HATE },
		{ "citizen_rebel", "zombie", limen::npc::HATE }, { "player_ally", "zombie", limen::npc::HATE }, { "player_ally_vital", "zombie", limen::npc::HATE }, { "citizen_passive", "zombie", limen::npc::FEAR },
		{ "citizen_passive", "player", limen::npc::LIKE },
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

const ext::valve::ActBusy* ext::valve::actBusyOf( const limen::stl::string& name ) {
	static limen::stl::unordered_map<limen::stl::string, ActBusy>* all = nullptr;
	static std::mutex guard;
	std::lock_guard<std::mutex> lock( guard );
	if ( !all ) {
		all = new limen::stl::unordered_map<limen::stl::string, ActBusy>;
		KeyValues root;
		ext::valve::parseKeyValues( root, limen::io::readAsString( "valve://scripts/actbusy.txt" ) );
		const KeyValues* list = root.children.empty() ? nullptr : &root.children.front();
		for ( const auto& entry : list ? list->children : limen::stl::vector<KeyValues>{} ) {
			if ( !entry.block ) continue;
			ActBusy busy;
			busy.entry = entry.get( "entry_sequence", entry.get( "entry_anim" ) );
			busy.busy = entry.get( "busy_sequence", entry.get( "busy_anim" ) );
			busy.exit = entry.get( "exit_sequence", entry.get( "exit_anim" ) );
			busy.least = (float) std::atof( entry.get( "min_time" ).c_str() ); busy.most = (float) std::atof( entry.get( "max_time" ).c_str() );
			if ( !busy.busy.empty() ) ( *all )[limen::string::lowercase( entry.key )] = busy;
		}
	}
	const auto found = all->find( limen::string::lowercase( name ) );
	return found != all->end() ? &found->second : nullptr;
}
namespace {
	// what a walker says (npc_metropolice.cpp's and npc_combine.cpp's sentences, by when they say them): each line one of its group's sentences,
	// said as its own (seeded by its map entity: its name and number), quiet as long as the longest of them; idle chatter half the times it comes
	// to it (Source's IdleSound breaks off as often); its allies within 15 m wait for one another (Source's squads speak in turn)
	void speech( Builder& b, ext::valve::Entity& keys, const limen::stl::string& voice ) {
		struct Group { const char* event; const char* group; float least, most, chance; int32_t priority; };
		static const Group COP[] = {
			{ "at 0", "IDLE", 8, 20, 0.5f, 0 }, { "alert 1", "HEARD_SOMETHING", 3, 6, 1, 1 }, { "alert 2", "GO_ALERT", 3, 6, 1, 1 }, { "found", "MONST_PLAYER", 5, 10, 1, 2 },
			{ "lost", "LOST_SHORT", 5, 15, 1, 0 }, { "hurt", "PAIN", 1, 1, 1, 3 }, { "die", "DIE", 0, 0, 1, 4 },
		};
		static const Group SOLDIER[] = {
			{ "at 0", "IDLE", 8, 20, 0.5f, 0 }, { "alert 2", "GO_ALERT", 3, 6, 1, 1 }, { "found", "ALERT", 5, 10, 1, 2 }, { "lost", "LOST_SHORT", 5, 15, 1, 0 },
			{ "active", "ANNOUNCE", 10, 20, 1, 1 }, { "hurt", "PAIN", 1, 1, 1, 3 }, { "die", "DIE", 0, 0, 1, 4 },
		};
		const bool cop = voice == "METROPOLICE";
		uint32_t seed = 2166136261u; // (a number from its map entity: its hammerid, else where it stands)
		for ( const char c : keys.has( "hammerid" ) ? keys.text( "hammerid" ) : keys.text( "origin" ) ) seed = ( seed ^ (uint8_t) c ) * 16777619u;
		limen::stl::unordered_map<limen::stl::string, limen::NpcBehavior::Line> lines;
		for ( const auto& group : cop ? limen::stl::vector<Group>( std::begin( COP ), std::end( COP ) ) : limen::stl::vector<Group>( std::begin( SOLDIER ), std::end( SOLDIER ) ) ) {
			limen::NpcBehavior::Line line;
			line.quiet = 0.5f;
			for ( const auto& said : ext::valve::sentencesOf( voice + "_" + group.group ) ) {
				line.sounds.emplace_back( FMT_FORMAT( "valve-sentence://{}@{}.wav", said.name, seed ) );
				line.quiet = std::max( line.quiet, said.length );
			}
			if ( line.sounds.empty() ) continue;
			line.again = { group.least, group.most }; line.chance = group.chance; line.priority = group.priority;
			lines[group.event] = std::move( line );
		}
		if ( !lines.empty() ) b.set( "npc.lines", lines ).set( "npc.apart", 15.0f );
	}
	// a walking soldier of Half-Life 2's (npc_metropolice.cpp, npc_combine_s.cpp over ai_basenpc.cpp): its model, its body (the Human hull, 13 by
	// 72 units, simulated), its weapon in hand (`additionalequipment`) shown on its right hand, what it plays by that weapon (only those of its
	// sequences read), it sees 2048 units 130 degrees about it, hears, fights from its weapon's reach closing in, hunts what it lost, looks into what
	// it heard, keeps its post
	// a kind of walker: its class's model ("" the map's), its health, walk and run (m/s), its faction ("" none), how it fights (its weapon in hand,
	// its own claws, or not at all), its voice (its sentences' groups' start, "" none)
	struct Kind { const char* classname; const char* model; float health, walk, run; const char* faction; enum Fight : uint8_t { NOT, ARMED, CLAWS } fight; const char* voice; };
	const Kind KINDS[] = {
		{ "npc_metropolice", "models/police.mdl", 40, 1.9f, 4.6f, "combine", Kind::ARMED, "METROPOLICE" }, // (sk_metropolice_health)
		{ "npc_combine_s", "", 50, 1.9f, 4.6f, "combine", Kind::ARMED, "COMBINE" }, // (sk_combine_s_health; its model the map's)
		{ "npc_citizen", "", 40, 1.9f, 4.6f, "citizen_passive", Kind::ARMED, "" }, // (sk_citizen_health; armed: a rebel's)
		{ "npc_alyx", "models/alyx.mdl", 80, 1.9f, 4.6f, "player_ally_vital", Kind::ARMED, "" },
		{ "npc_barney", "models/barney.mdl", 80, 1.9f, 4.6f, "player_ally_vital", Kind::ARMED, "" },
		{ "npc_monk", "models/monk.mdl", 100, 1.9f, 4.6f, "player_ally", Kind::ARMED, "" },
		{ "npc_vortigaunt", "models/vortigaunt.mdl", 100, 1.9f, 4.6f, "player_ally", Kind::CLAWS, "" }, // (its zap: ext::valve::npcClaws)
		{ "npc_dog", "models/dog.mdl", 1000, 1.9f, 5.0f, "player_ally_vital", Kind::NOT, "" },
		{ "npc_kleiner", "models/kleiner.mdl", 100, 1.6f, 3.0f, "player_ally_vital", Kind::NOT, "" },
		{ "npc_eli", "models/eli.mdl", 100, 1.2f, 1.2f, "player_ally_vital", Kind::NOT, "" },
		{ "npc_mossman", "models/mossman.mdl", 100, 1.6f, 3.0f, "player_ally_vital", Kind::NOT, "" },
		{ "npc_breen", "models/breen.mdl", 100, 1.6f, 3.0f, "", Kind::NOT, "" },
		{ "npc_gman", "models/gman.mdl", 100, 1.6f, 3.0f, "", Kind::NOT, "" },
		{ "generic_actor", "", 100, 1.6f, 3.0f, "", Kind::NOT, "" },
		// zombies (sk_zombie_health 50, sk_fastzombie_health 50, sk_zombie_poison_health 175): their claws (ext::valve::npcClaws)
		{ "npc_zombie", "models/zombie/classic.mdl", 50, 0.9f, 0.9f, "zombie", Kind::CLAWS, "" },
		{ "npc_fastzombie", "models/zombie/fast.mdl", 50, 2.0f, 6.0f, "zombie", Kind::CLAWS, "" },
		{ "npc_poisonzombie", "models/zombie/poison.mdl", 175, 0.7f, 0.7f, "zombie", Kind::CLAWS, "" },
	};
	const Kind* kindOf( const limen::stl::string& classname ) { for ( const auto& k : KINDS ) if ( classname == k.classname ) return &k; return nullptr; }
	void walker( Builder& b, ext::valve::Entity& keys, const Kind& kind ) {
		const auto model = ext::valve::modelOfNpc( keys );
		const float health = kind.health, walk = kind.walk, run = kind.run;
		const auto file = "valve://" + model;
		limen::stl::string weapon = kind.fight == Kind::ARMED ? limen::string::lowercase( keys.text( "additionalequipment" ) ) : limen::stl::string();
		if ( weapon == "0" || weapon == "none" ) weapon.clear();
		if ( kind.fight == Kind::CLAWS ) weapon = "claws/" + keys.text( "classname" );
		const bool fights = !weapon.empty();
		// (a citizen with a gun is a rebel: Source's CLASS_PLAYER_ALLY over its CLASS_CITIZEN_PASSIVE)
		const limen::stl::string faction = keys.text( "classname" ) == "npc_citizen" && ( fights || keys.number( "citizentype", 0.0 ) == 3.0 ) ? limen::stl::string( "citizen_rebel" ) : limen::stl::string( kind.faction );
		ext::valve::npcModel( b, model, "eyes", { "anim_attachment_RH" }, "", "", "" );
		// its activities, and those its weapon has it play instead (its acttable: weapon.activities), as its model has them; its clips those alone
		// (a whole animation set read for each kind is slow)
		limen::stl::vector<ext::valve::Sequence> sequences;
		ext::valve::mdlSequences( file, sequences );
		limen::stl::vector<limen::stl::string> wanted = { "ACT_IDLE", "ACT_IDLE_ANGRY", "ACT_WALK", "ACT_RUN", "ACT_RANGE_ATTACK1" };
		if ( kind.fight == Kind::CLAWS ) wanted.emplace_back( "ACT_MELEE_ATTACK1" );
		for ( const auto& [ own, instead ] : ext::valve::weaponActivities( weapon ) ) wanted.emplace_back( instead );
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> activities;
		limen::stl::vector<limen::stl::string> clips;
		limen::stl::string shapes = ext::valve::mdlVariant( model, 0, 0 );
		for ( const auto& s : sequences ) if ( std::find( wanted.begin(), wanted.end(), s.activity ) != wanted.end() && std::find( clips.begin(), clips.end(), s.name ) == clips.end() ) {
			activities[s.activity].emplace_back( s.name );
			clips.emplace_back( s.name );
			shapes += "#" + s.name;
		}
		// what scripts play on it (scripted_sequence's idles and actions, act busy's), by the names they give them (Source's are any case); an
		// activity (act busy's ACT_BUSY_STAND) its sequences of it
		for ( const auto& name : keys.scripted ) {
			const bool activity = name.starts_with( "ACT_" );
			for ( const auto& s : sequences ) if ( activity ? s.activity == name : limen::string::lowercase( s.name ) == limen::string::lowercase( name ) ) {
				if ( std::find( clips.begin(), clips.end(), s.name ) == clips.end() ) { clips.emplace_back( s.name ); shapes += "#" + s.name; }
				if ( activity ) { auto& list = activities[name]; if ( std::find( list.begin(), list.end(), s.name ) == list.end() ) list.emplace_back( s.name ); }
				else { if ( name != s.name ) activities[name] = { s.name }; break; }
			}
		}
		b.set( "npc.activities", activities ).set( "graph.valve.sequences", clips ).set( "graph.key", shapes ).set( "graph.renderer.skinned", true );
		b.set( "npc.move.motor", limen::stl::string( "body" ) ).set( "npc.move.walk", walk ).set( "npc.move.run", run ).set( "npc.move.turn", 360.0f );
		b.set( "npc.move.standing", limen::stl::string( "ACT_IDLE" ) ).set( "npc.move.wary", limen::stl::string( "ACT_IDLE_ANGRY" ) );
		b.set( "npc.move.walking", limen::stl::string( "ACT_WALK" ) ).set( "npc.move.running", limen::stl::string( "ACT_RUN" ) );
		b.set( "physics.type", limen::stl::string( "capsule" ) ).set( "physics.radius", 13.0f * UNITS ).set( "physics.height", ( 72.0f - 26.0f ) * UNITS );
		b.set( "physics.offset", pod::Vector3f{ 0, 36.0f * UNITS, 0 } ).set( "physics.mass", 80.0f ).set( "physics.inertia", false ).set( "physics.friction", 0.9f );
		// (a shadow body in Source: the player, a thrown prop, never shove it; it pushes what it walks into)
		b.set( "physics.category", limen::stl::string( "npc" ) ).set( "physics.mask", limen::stl::string( "npc" ) ).set( "physics.steady", true );
		keys.bodied = true;
		if ( fights ) b.behavior( "AttackBehavior" ).behavior( "SearchBehavior" );
		b.behavior( "PatrolBehavior" ).behavior( "HealthBehavior" ).behavior( "PerformBehavior" ); // (Perform: what scripts give it)
		b.set( "health.health", (float) keys.number( "health", health ) ).set( "health.death.ragdoll", true ).set( "health.death.solid", false );
		// (its ragdoll Source's client-side one: it meets the world alone, walked through, never shoved by an NPC or what is dropped on it)
		b.set( "graph.ragdoll.debris", true );
		// its blood (Source's BLOOD_COLOR_RED, an antlion's, a headcrab's and a zombie's BLOOD_COLOR_YELLOW)
		{
			const auto cls = keys.text( "classname" );
			const bool yellow = cls.starts_with( "npc_antlion" ) || cls.find( "headcrab" ) != limen::stl::string::npos || cls.find( "zombie" ) != limen::stl::string::npos;
			b.set( "health.blood", yellow ? pod::Vector4f{ 0.55f, 0.45f, 0.05f, 1.0f } : pod::Vector4f{ 0.45f, 0.02f, 0.02f, 1.0f } );
		}
		if ( !faction.empty() ) b.set( "actor.faction", faction );
		b.set( "actor.class", keys.text( "classname" ) );
		// a metrocop leaves the player be while the player is no criminal yet (gordon_precriminal on: npc_metropolice.cpp's IRelationType), unless
		// the player has hurt it in the last 15 s (Source's chase is 3 to 7 s, for a shove: a shot is more)
		if ( keys.text( "classname" ) == "npc_metropolice" ) {
			limen::NpcBehavior::Regard tolerated;
			tolerated.who = "!player"; tolerated.disposition = "neutral"; tolerated.quest = "gordon_precriminal"; tolerated.provoked = 15.0f;
			b.set( "npc.relations", limen::stl::vector<limen::NpcBehavior::Regard>{ tolerated } );
		}
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ ::cone( 130.0f, 2048.0f ) } );
		b.set( "npc.hearing.reach", 1.0f );
		// (one hurt: its squad knows who did it, those within the 512 units AdministerJustice sends a metrocop's from)
		b.set( "npc.memory.shared", 512.0f * UNITS );
		b.set( "npc.aim.yaw limits", pod::Vector2f{ -45, 45 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.cone", 15.0f );
		// (its aim bends its body by the pose parameters its sequences' aim layers are weighed by: Source's yaw turns left)
		b.set( "npc.aim.parameters.yaw", limen::stl::string( "aim_yaw" ) ).set( "npc.aim.parameters.pitch", limen::stl::string( "aim_pitch" ) ).set( "npc.aim.parameters.ways", pod::Vector2f{ -1, 1 } );
		b.set( "npc.look.node", limen::stl::string( "ValveBiped.Bip01_Head1" ) ); // (a scene's look turns its head: the biped's)
		// (its eyes, the import's eye.N bones, the rest of the way; the player looked at within 128 units, Source's actors' idle look)
		b.set( "npc.look.eyes", limen::stl::string( "eye." ) ).set( "npc.look.near", 128.0f * UNITS );
		b.set( "attack.reach", 1024.0f * UNITS ).set( "attack.lost", 1.5f ).set( "attack.grace.player", 0.3f ).set( "attack.grace.other", 0.2f );
		b.set( "attack.fire.burst", 4u ).set( "attack.fire.pause", 0.8f );
		b.set( "attack.activities", limen::stl::vector<limen::stl::string>{ "ACT_RANGE_ATTACK1" } );
		b.set( "search.time", 8.0f ).set( "patrol.idle", limen::stl::string( "post" ) );
		// (only the Combine keep their posts: a citizen, one of its people, a zombie stays where it was left; the player's own follow whom
		// ai_goal_follow says)
		if ( faction != "combine" ) b.set( "patrol.post", false );
		if ( faction != "combine" && faction != "zombie" ) b.behavior( "FollowBehavior" );
		// (the player's allies and citizens make way for one who walks into them, the player too: Source's CAI_PlayerAlly, its companions')
		if ( faction != "combine" && faction != "zombie" ) b.behavior( "MakeWayBehavior" );
		if ( kind.voice[0] ) ::speech( b, keys, kind.voice );
		if ( !weapon.empty() ) {
			b.behavior( "InventoryBehavior" );
			b.set( "inventory.items", limen::stl::vector<limen::stl::string>{ FMT_FORMAT( "valve-item://{}.json", weapon ) } );
			b.set( "inventory.held", (int32_t) 0 ).set( "inventory.takes", false );
			if ( kind.fight == Kind::ARMED ) b.set( "inventory.hand", limen::stl::string( "ValveBiped.Bip01_R_Hand" ) ); // (claws are in no hand)
		}
	}
}
bool ext::valve::describeNpc( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, Builder& b, int flags ) {
	const auto classname = keys.text( "classname" );
	// a rule of how some regard others (ai_relationship.cpp): subject, target (names or classes; !player), disposition 1 hate 2 fear 3 like 4
	// neutral, rank, radius (0 any), StartActive, Reciprocal
	// Half-Life 2's walkers: metrocops, soldiers, citizens, its people, zombies (::KINDS)
	if ( const auto* kind = ::kindOf( classname ) ) { ::walker( b, keys, *kind ); return true; }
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
		b.set( "physics.type", "hull" ).set( "physics.mass", 30.0f ).set( "physics.model mass", true ).set( "physics.category", "dynamic" ); // (its .phy: on its legs, it tips)
		keys.bodied = true;
		b.set( "holdable", true ); keys.holdable = true; // (npc_turret_floor.h's Use: PickupObject, its mass and size not limited)
		b.set( "carried.upright", true ); // (taken not upright, it is carried upright: its HasPreferredCarryAnglesForPlayer)
		b.set( "actor.faction", limen::stl::string( citizen ? "player_ally" : "combine" ) ).set( "actor.class", classname );
		b.set( "npc.on", ( flags & 64 ) == 0 );
		b.set( "npc.sight.cones", limen::stl::vector<limen::NpcBehavior::Cone>{ ::cone( 132.8f, 1200.0f ) } );
		b.set( "npc.sight.portals", false );
		b.set( "npc.sight.pitch", 28.0f ).set( "npc.sight.near", 64.0f * UNITS );
		// (UpdateFacing: two thirds of the way a think, 0.05 s, at most 18 degrees of it: 240 a second)
		b.set( "npc.aim.speed", 240.0f ).set( "npc.aim.follow", 13.33f ).set( "npc.aim.yaw limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -15, 15 } );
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
limen::stl::string ext::valve::modelOfNpc( const Entity& keys ) {
	const auto classname = keys.text( "classname" );
	auto model = limen::string::lowercase( keys.text( "model" ) );
	for ( auto& c : model ) if ( c == '\\' ) c = '/';
	if ( classname == "npc_combine_s" && model.empty() ) return "models/combine_soldier.mdl";
	// a citizen: its own (unique, or the map's), else one of its type's group (1 downtrodden, 2 refugee, 3 rebel), by its map entity
	if ( classname == "npc_citizen" ) {
		const int type = (int) keys.number( "citizentype", 0.0 );
		if ( !model.empty() && ( type == 0 || type == 4 ) ) return model;
		uint32_t seed = 2166136261u;
		for ( const char c : keys.text( "hammerid", keys.text( "origin" ) ) ) seed = ( seed ^ (uint8_t) c ) * 16777619u;
		const bool female = ( seed >> 8 ) % 3 == 0;
		return FMT_FORMAT( "models/humans/group0{}/{}_0{}.mdl", type == 2 ? 2 : type == 3 ? 3 : 1, female ? "female" : "male", female ? 1 + seed % 7 : 1 + seed % 9 );
	}
	// the map's, but where Source sets its own whatever the map says (Spawn's SetModel: the monk, the dog, Mossman, the G-Man, the zombies);
	// its kind's when it has none (Breen's torso for the monitors, breen_monitor.mdl, is the map's: npc_breen.cpp)
	static const char* const OWN[] = { "npc_monk", "npc_dog", "npc_mossman", "npc_gman", "npc_zombie", "npc_fastzombie", "npc_poisonzombie" };
	const bool own = std::any_of( std::begin( OWN ), std::end( OWN ), [&]( const char* c ) { return classname == c; } );
	if ( !model.empty() && !own ) return model;
	if ( const auto* kind = ::kindOf( classname ); kind && kind->model[0] ) return kind->model;
	return model;
}
bool ext::valve::describesNpc( const limen::stl::string& classname ) {
	return classname == "npc_turret_floor" || classname == "npc_turret_ceiling" || classname == "npc_bullseye" || classname == "ai_relationship"
		|| ::kindOf( classname );
}
#endif
