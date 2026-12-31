// dark objects as engine classes, at import: doors -> Mover, button scripts -> Button, traps -> Relay/Remove/Teleport/TextMessage/AmbientSound,
// quest bits -> QuestBit, edge triggers -> Trigger, moving terrain -> a lift on its TPath nodes, switched lights -> LightControl, TweqModels -> Flipbook,
// Contains -> Inventory (its contents Items, stowed), FrobInfo's Move -> Item, System Shock 2's guns and melee weapons -> Weapon, its clips -> ammo
// SwitchLink and ControlDevice carry signals; scripts of one class make one of it
#include <limen/config.h>
#if LIMEN_USE_LGS
#include <limen/ext/lgs/mis.h>
#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/file.h>
#include <limen/utils/math/quaternion.h>

#include <algorithm>
#include <cmath>

namespace {
	using Link = ext::lgs::DarkObject::Link;
	bool among( const limen::stl::string& name, std::initializer_list<const char*> names ) { return std::any_of( names.begin(), names.end(), [&]( const char* n ) { return name == n; } ); }
	// set already, e.g. by an export read first
	bool isSet( const limen::description::Builder& builder, const char* name ) {
		limen::description::Value value;
		return limen::description::find( builder.draft().values, limen::description::hashOf( name ), value );
	}
	// dark links as engine links, deduplicated: flavor -> relation, the other end's id -> target
	limen::stl::vector<limen::io::Link> linked( const limen::stl::vector<Link>& list ) {
		limen::stl::vector<limen::io::Link> links;
		for ( const auto& from : list ) {
			if ( !from.object ) continue;
			limen::io::Link link;
			link.relation = from.flavor;
			link.target = FMT_FORMAT( "#{}", *from.object );
			if ( std::find( links.begin(), links.end(), link ) == links.end() ) links.emplace_back( std::move( link ) );
		}
		return links;
	}
	// a schema query by its class tags
	limen::stl::string tagged( const limen::stl::string& tags, const char* rest ) { return "tags:" + ( tags.empty() ? limen::stl::string( rest ) : tags + ", " + rest ); }
	// what an AI says, its voice's lines as the engine's: quiet a couple of seconds after each (the game waits for its schema to end: a line of
	// its runs a second or two)
	limen::stl::unordered_map<limen::stl::string, limen::NpcBehavior::Line> linesOf( const ext::lgs::DarkObject::Guard& g ) {
		limen::stl::unordered_map<limen::stl::string, limen::NpcBehavior::Line> lines;
		for ( const auto& [ event, from ] : g.lines ) {
			auto& line = lines[event];
			line.sounds = from.sounds; line.quiet = 2.0f; line.again = { from.again[0], from.again[1] }; line.priority = from.priority;
		}
		return lines;
	}

	// the game's teams as NPC factions (aiteams.h: 0 good, the player's; 1 neutral; 2-6 bad 1-5): any two teams that are not neutral and not the
	// same are opponents (AITeamCompare), told as the add-on comes and forgotten as it goes
	limen::stl::string factionOf( int32_t team ) { return team <= 0 ? limen::stl::string( "player" ) : team == 1 ? limen::stl::string( "dark:neutral" ) : FMT_FORMAT( "dark:bad{}", std::min( team, 6 ) - 1 ); }
	static limen::init::Registration darkTeams( []{
		for ( int32_t a = 0; a <= 6; ++a ) for ( int32_t b = 0; b <= 6; ++b ) if ( a != b && a != 1 && b != 1 ) limen::npc::relate( ::factionOf( a ), ::factionOf( b ), { limen::npc::HATE, 0 } );
	}, []{
		for ( int32_t team = 2; team <= 6; ++team ) limen::npc::forget( ::factionOf( team ) );
	} );

	// the engine role a script gives its object
	enum Role : uint32_t {
		STD_DOOR = 1u << 0, // a frob opens or shuts its door
		MOMENTARY = 1u << 1, TOGGLE = 1u << 2, CARD = 1u << 3, // a Button; a card's is locked unless Locked is false
		GRAVITY_ROOM = 1u << 4,
		REMOVE = 1u << 5, REMOVE_BY_NAME = 1u << 6, TELEPORT = 1u << 7,
		QUEST = 1u << 8, QUEST_USE = 1u << 9,
		RELAY = 1u << 10, ONCE = 1u << 11, DELAY = 1u << 12, INVERT = 1u << 13, REQUIRE_ALL = 1u << 14, REQUIRE_QUEST = 1u << 15, REQUIRE_NOT_QUEST = 1u << 16,
		LIGHT = 1u << 17, HUM = 1u << 18,
		SOUND_TRAP = 1u << 19,
		MESSAGE = 1u << 20,
		TAKES_USE = 1u << 21, // its frob is its own: no Button of none
		TWEQ_TRAP = 1u << 22, // TurnOn runs its tweqs forward, TurnOff back
		// System Shock 2's: what a use of an item does (the manual's: a med hypo heals ten, a medical kit to full, a portable battery fully replenishes
		// one item), and a recharging station, which recharges all powered weapons
		HEAL = 1u << 23, HEAL_FULL = 1u << 24, BATTERY = 1u << 25, RECHARGER = 1u << 26,
		APPARITION = 1u << 27, // a ghost: unseen until its scene fades it in (ApparBegin), out at its end (ApparEnd)
		PICTURE = 1u << 28, // a picture frame: a frob shows its next picture (its TweqModels'), round
	};
	// dark's scripts, case-insensitive; unlisted ones have no role
	struct Script { const char* name; uint32_t roles; };
	constexpr Script SCRIPTS[] = {
		{ "stddoor", STD_DOOR | TAKES_USE },
		{ "basebutton", MOMENTARY }, { "tweqbutton", MOMENTARY }, { "tweqdepressable", MOMENTARY }, { "frobqb", MOMENTARY | QUEST_USE },
		{ "twostatebutton", TOGGLE }, { "traptweq", TOGGLE | TWEQ_TRAP }, { "tweqtrap", TOGGLE | TWEQ_TRAP }, { "tweqable", TOGGLE },
		{ "tweqlockedbutton", CARD },
		{ "zerogravroom", GRAVITY_ROOM },
		{ "trapdestroyer", REMOVE }, { "trapdestroy", REMOVE }, { "trapterminator", REMOVE | TAKES_USE }, { "destroyallbyname", REMOVE_BY_NAME | TAKES_USE },
		{ "trapteleport", TELEPORT | TAKES_USE },
		{ "trapqbset", QUEST | RELAY }, { "trapquestbitsimple", QUEST },
		{ "relaytrap", RELAY }, { "traprouter", RELAY }, { "elevatorbutton", RELAY }, { "rerouteelevatorbutton", RELAY }, { "trapsignal", RELAY },
		{ "trapemail", RELAY }, // its e-mail a LogBehavior (its log); the traps it leads to go on
		{ "oncerouter", RELAY | ONCE }, { "trapdelay", RELAY | DELAY }, { "trapinverter", RELAY | INVERT }, { "requirealltrap", RELAY | REQUIRE_ALL },
		{ "trapqbfilter", RELAY | REQUIRE_QUEST }, { "trapqbnegfilter", RELAY | REQUIRE_NOT_QUEST },
		{ "baselight", LIGHT | TAKES_USE }, { "lightsoundon", LIGHT | HUM | TAKES_USE },
		{ "trapsound", SOUND_TRAP }, { "trapsoundamb", SOUND_TRAP },
		{ "trapmessage", MESSAGE | TAKES_USE },
		{ "medpatchscript", HEAL }, { "medkitscript", HEAL_FULL }, { "battery", BATTERY }, { "energystation", RECHARGER | TAKES_USE },
		{ "apparition", APPARITION },
		{ "pictureswap", PICTURE | TAKES_USE },
		// an egg opens (its model tweq) as it is turned on, its tripwire's: what it lets out, its own (LauncherBehavior)
		{ "grubegg", TWEQ_TRAP }, { "swarmeregg", TWEQ_TRAP }, { "gooegg", TWEQ_TRAP },
	};
	// a log's (System Shock 2's e-mail or audio log) settings
	void logOf( limen::description::Builder& builder, const ext::lgs::DarkObject::Log& log ) {
		builder.set( "log.id", log.id ).set( "log.group", log.group ).set( "log.title", log.title ).set( "log.text", log.text ).set( "log.sound", log.sound ).set( "log.seconds", log.seconds );
	}
	uint32_t rolesOf( const limen::stl::vector<limen::stl::string>& scripts ) {
		uint32_t roles = 0;
		for ( const auto& script : scripts ) {
			const auto name = limen::string::lowercase( script );
			for ( const auto& known : SCRIPTS ) if ( name == known.name ) roles |= known.roles;
		}
		return roles;
	}
}

bool ext::lgs::describeClass( limen::graph::ImportContext& import, const pod::Node& node, const DarkObject& dark ) {

	if ( dark.id < 0 ) return false;
	// a room's box belongs to its room object, but for an EmailRoom's e-mail, given as one comes into it
	if ( dark.room ) {
		if ( !dark.log ) return false;
		auto& builder = limen::graph::builderOf( import, node );
		::logOf( builder, *dark.log );
		builder.set( "log.enter", true );
		builder.behavior( "LogBehavior" );
		return true;
	}
	return ext::lgs::describeClass( limen::graph::builderOf( import, node ), dark );
}
// (the object's description itself: a mission's node's, or an archetype's alone, an item given from the spawn menu: limen::inventory::offer)
bool ext::lgs::describeClass( limen::description::Builder& builder, const DarkObject& dark ) {
	bool wrote = false;
	// signals go along these
	if ( !::isSet( builder, "io.signals" ) ) {
		builder.set( "io.signals", limen::stl::vector<limen::stl::string>{ "SwitchLink", "ControlDevice" } );
		wrote = true;
	}
	// target name: its own; class: its archetype's
	if ( !dark.name.empty() && !::isSet( builder, "io.name" ) ) {
		builder.set( "io.name", dark.name );
		wrote = true;
	}
	if ( !dark.archetype.empty() && dark.archetype != "Unknown" && !::isSet( builder, "io.kind" ) ) {
		builder.set( "io.kind", dark.archetype );
		wrote = true;
	}
	// id ("#id" targets), its links, and the links to it (RequireAll reads those)
	if ( !builder.draft().id.valid() ) {
		builder.id( limen::description::Id::of( std::to_string( dark.id ) ) );
		wrote = true;
	}
	if ( !dark.links.empty() && !::isSet( builder, "io.links" ) ) {
		auto links = ::linked( dark.links );
		// (an AI signal trap tells the AIs it switches to perform its signal as it passes on: TrapSignal's)
		if ( !dark.signal.empty() ) for ( const auto& from : dark.links ) if ( from.flavor == "SwitchLink" && from.object ) {
			limen::io::Link told;
			told.relation = "OnTrigger"; told.target = FMT_FORMAT( "#{}", *from.object ); told.input = "Perform"; told.parameter = dark.signal;
			links.emplace_back( told );
		}
		builder.set( "io.links", links );
		wrote = true;
	}
	if ( !dark.from.empty() && !::isSet( builder, "io.from" ) ) {
		builder.set( "io.from", ::linked( dark.from ) );
		wrote = true;
	}
	// what it holds (Contains: a crate's or a body's loot, an AI's things): its inventory, given to who frobs it, falling where it dies
	limen::stl::vector<limen::stl::string> contents;
	for ( const auto& link : dark.links ) if ( link.flavor == "Contains" && link.object ) contents.emplace_back( FMT_FORMAT( "#{}", *link.object ) );
	if ( !contents.empty() && !::isSet( builder, "inventory.items" ) ) {
		builder.set( "inventory.items", contents );
		builder.behavior( "InventoryBehavior" );
		wrote = true;
	}
	// an item: what is held (stowed from its start: it is not where the mission left it) and what a frob picks up (FrobInfo's Move)
	const bool contained = std::any_of( dark.from.begin(), dark.from.end(), []( const Link& link ) { return link.flavor == "Contains"; } );
	const bool picked = ( dark.frob & 1 ) != 0;
	if ( ( contained || picked ) && !::isSet( builder, "item.take" ) ) {
		builder.set( "item.take", true );
		builder.set( "item.stowed", contained );
		if ( !dark.name.empty() || dark.archetype != "Unknown" ) builder.set( "item.name", dark.name.empty() ? dark.archetype : dark.name );
		builder.set( "item.sound", limen::stl::string( "schema:pickup_item" ) ); // (shkfsys.cpp's, as the player picks it up)
		builder.behavior( "ItemBehavior" );
		wrote = true;
	}
	// a guard (System Shock 2's camera or turret) as the engine's NPC: what it sees, how soon it knows, how it turns; a camera scans, follows the
	// player once it is aware of it at 2 and sounds its alarm at 3 (its cameraalert script: TurnOn along its links); a turret pops up at 3, turns,
	// fires its gun's bursts, closes at 1
	if ( dark.guard ) {
		const auto& g = *dark.guard;
		builder.behavior( "ActorBehavior" ).behavior( "NpcBehavior" ).behavior( "PatrolBehavior" );
		if ( g.camera ) builder.behavior( "AlarmBehavior" );
		else builder.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "DeployBehavior" );
		builder.set( "actor.faction", ::factionOf( g.team ) ).set( "actor.class", limen::stl::string( g.camera ? "camera" : "turret" ) );
		limen::stl::vector<limen::NpcBehavior::Cone> cones;
		for ( const auto& c : g.cones ) { limen::NpcBehavior::Cone cone; cone.angle = c.angle; cone.height = c.height; cone.range = c.range; cone.level = 3; cone.alerts = c.alerts; cone.behind = c.behind; cones.emplace_back( cone ); }
		if ( !cones.empty() ) builder.set( "npc.sight.cones", cones );
		builder.set( "npc.sight.turns", true ).set( "npc.sight.portals", false );
		builder.set( "npc.eye", limen::NpcBehavior::Place{ "", pod::Vector3f{ 0, g.eye, 0 } } ).set( "actor.eye", pod::Vector3f{ 0, g.eye, 0 } ); // (its eye at its place: the game's zOffset)
		builder.set( "npc.memory.moderate", g.moderate ).set( "npc.memory.reaction", g.reaction ).set( "npc.memory.alerted", g.reaction ).set( "npc.memory.near", g.near );
		builder.set( "npc.memory.decay", g.decay ).set( "npc.memory.free", g.free ).set( "npc.memory.forget", 120.0f );
		builder.set( "npc.memory.floor", g.floor ).set( "npc.memory.most", g.most ).set( "npc.memory.engage", g.engage ).set( "npc.memory.hurts", !g.camera ); // (cameras: AI_NoticeDmg false)
		builder.set( "npc.hearing.reach", g.hearing );
		// (a camera's: camto1..3 as it comes up, cambak as it calms, camat2..3 while it stays; only those, as cAICamera::OnAlertness says them: it
		// says nothing as it loses sight of one, still on its guard until it calms)
		if ( !g.lines.empty() ) {
			auto lines = ::linesOf( g );
			if ( g.camera ) for ( const char* quiet : { "found", "lost", "active", "hurt", "die" } ) lines.erase( quiet );
			builder.set( "npc.lines", lines );
		}
		if ( g.silent ) builder.set( "npc.silent", true );
		if ( g.frozen ) builder.set( "npc.frozen", true );
		if ( !g.yaw.empty() ) builder.set( "npc.aim.yaw", g.yaw );
		// (a Dark model faces its +x: the engine's +x, a quarter turn off its forward)
		builder.set( "npc.aim.speed", g.turn ).set( "npc.aim.yaw limits", pod::Vector2f{ -180, 180 } ).set( "npc.aim.rest", pod::Vector2f{ 90, 0 } );
		if ( g.camera ) {
			const float half = std::max( 1.0f, 0.5f * std::fabs( g.scanTo - g.scanFrom ) );
			builder.set( "npc.aim.pitch limits", pod::Vector2f{ -90, 90 } );
			builder.set( "npc.aim.sweep", pod::Vector2f{ half, 0 } ).set( "npc.aim.sweep rate", pod::Vector2f{ g.scanSpeed / half, 0 } );
			builder.set( "alarm.follows", (uint8_t) 2 ).set( "alarm.hold", std::max( 0.5f, g.free ) ).set( "alarm.signals", true );
			builder.set( "patrol.idle", limen::stl::string( "sweep" ) );
			// (green calm and at 1, yellow at 2, red at 3: its CameraAlert script's models, its skins; broken once dead)
			if ( dark.alertModels.size() == 4 ) {
				builder.behavior( "AnimatedBehavior" ).set( "animated.skins", dark.alertModels ).set( "animated.skin", (int32_t) 0 );
				builder.set( "npc.skins", limen::stl::vector<int32_t>{ 0, 0, 1, 2 } ).set( "npc.death.skin", (int32_t) 3 );
			}
			// its death: its class's (camdie: CreatureType Camera, Event Death) and its sparks
			if ( !dark.tags.empty() ) builder.set( "health.death.sound", ::tagged( dark.tags, "Event Death" ) );
			builder.set( "health.death.flash", pod::Vector4f{ 1.0f, 0.85f, 0.5f, 1.0f } );
		} else {
			builder.set( "npc.aim.pitch limits", pod::Vector2f{ -g.pitch, g.pitch } ).set( "npc.aim.cone", g.cone ).set( "npc.aim.sweep", pod::Vector2f{ 0, 0 } );
			// (it opens at 3 where it pops up, looks about while over 1)
			builder.set( "deploy.wakes", (uint8_t) 3 ).set( "search.calm", (uint8_t) 1 ).set( "search.time", 0.0f );
			builder.set( "attack.grace.player", 0.0f ).set( "attack.grace.other", 0.0f );
			if ( !g.slide.empty() ) builder.set( "deploy.slide.node", g.slide ).set( "deploy.slide.open", g.slideOpen ).set( "deploy.slide.speed", g.slideSpeed );
			builder.set( "attack.fire.burst", (uint32_t) g.burst ).set( "attack.fire.pause", g.pause );
			builder.set( "deploy.sounds.open", limen::stl::string( "schema:turopen" ) ).set( "deploy.sounds.close", limen::stl::string( "schema:turclose" ) );
			builder.set( "patrol.idle", limen::stl::string( "ahead" ) );
			if ( g.muzzled ) builder.set( "npc.muzzles", limen::stl::vector<limen::NpcBehavior::Place>{ { g.yaw, g.muzzle } } );
			if ( g.gun ) {
				builder.behavior( "InventoryBehavior" );
				builder.set( "inventory.items", limen::stl::vector<limen::stl::string>{ FMT_FORMAT( "dark-object://gun/{}.json", g.gun ) } ).set( "inventory.held", (int32_t) 0 ).set( "inventory.takes", false );
			}
		}
		wrote = true;
	}
	// a walker (System Shock 2's hybrids, monkeys, midwives...) as the engine's NPC: it sees and knows as a guard does, walks and runs on its body
	// (the motor) over the mission's navigation, closes in to fight (its swing within its reach, its shot from as far as its ranges let), looks for one
	// it lost, keeps its post; its clips by activity (its mission's animations on its skin)
	if ( dark.walker ) {
		const auto& w = *dark.walker;
		const auto& g = w.senses;
		const bool apparition = ( ::rolesOf( dark.scripts ) & APPARITION ) != 0;
		builder.behavior( "ActorBehavior" ).behavior( "NpcBehavior" );
		if ( !apparition ) builder.behavior( "AttackBehavior" ).behavior( "SearchBehavior" ).behavior( "PatrolBehavior" );
		builder.set( "actor.faction", ::factionOf( g.team ) ).set( "actor.class", w.set );
		limen::stl::vector<limen::NpcBehavior::Cone> cones;
		for ( const auto& c : g.cones ) { limen::NpcBehavior::Cone cone; cone.angle = c.angle; cone.height = c.height; cone.range = c.range; cone.level = 3; cone.alerts = c.alerts; cone.behind = c.behind; cones.emplace_back( cone ); }
		if ( !cones.empty() ) builder.set( "npc.sight.cones", cones );
		builder.set( "npc.sight.portals", false );
		builder.set( "npc.eye", limen::NpcBehavior::Place{ w.eye, pod::Vector3f{ 0, w.eye.empty() ? g.eye : 0.0f, 0 } } ).set( "actor.eye", pod::Vector3f{ 0, g.eye, 0 } );
		builder.set( "npc.memory.moderate", g.moderate ).set( "npc.memory.reaction", g.reaction ).set( "npc.memory.alerted", g.reaction ).set( "npc.memory.near", g.near );
		builder.set( "npc.memory.decay", g.decay ).set( "npc.memory.free", g.free ).set( "npc.memory.forget", 120.0f );
		builder.set( "npc.memory.floor", g.floor ).set( "npc.memory.most", g.most ).set( "npc.memory.engage", g.engage ).set( "npc.memory.hurts", true );
		builder.set( "npc.hearing.reach", g.hearing );
		if ( !g.lines.empty() ) builder.set( "npc.lines", ::linesOf( g ) );
		if ( g.silent ) builder.set( "npc.silent", true );
		if ( g.frozen ) builder.set( "npc.frozen", true );
		// (a Dark model faces its +x: the engine's +x, a quarter turn off its forward)
		builder.set( "npc.aim.rest", pod::Vector2f{ 90, 0 } ).set( "npc.aim.yaw limits", pod::Vector2f{ -60, 60 } ).set( "npc.aim.pitch limits", pod::Vector2f{ -60, 60 } );
		builder.set( "npc.aim.speed", 180.0f ).set( "npc.aim.cone", 15.0f );
		builder.set( "npc.move.motor", limen::stl::string( "body" ) ).set( "npc.move.walk", w.walk ).set( "npc.move.run", w.run ).set( "npc.move.turn", 180.0f );
		// one that flies (an overlord, a swarm: AI_MoveZOffset) goes along its way as high over the floor, its body carried (massless: it does not fall)
		if ( w.above > 0.0f ) builder.set( "npc.move.motor", limen::stl::string( "path" ) ).set( "npc.move.above", w.above ).set( "physics.mass", 0.0f );
		else if ( w.mass > 0.0f ) builder.set( "physics.mass", w.mass ).set( "physics.linearFactor", pod::Vector3f{ 1, 1, 1 } ); // (a grub at rest in its mission: a body that walks has weight, and goes every way)
		// a grub leaps at what it hunts; a swarm draws back after it strikes, and closes in again
		if ( w.leap.reach > 0.0f ) builder.set( "attack.leap.reach", w.leap.reach ).set( "attack.leap.speed", w.leap.forward ).set( "attack.leap.every", pod::Vector2f{ w.leap.least, w.leap.most } );
		if ( w.withdraw > 0.0f ) builder.set( "attack.withdraw", w.withdraw );
		// (a swarm is a cloud of bugs: shot, in no one's way)
		if ( w.set == "swarmer" ) builder.set( "physics.category", limen::stl::string( "loot" ) ).set( "physics.mask", limen::stl::string( "none" ) );
		// an apparition (a ghost, a creature with no body: NonPhysCreature) goes through all, unseen by NPCs, until its scene fades it in: its
		// script's, as see-through as it is drawn, 0.05 more each tenth of a second, saying its sound (ObjSoundName) and looping its class's
		// (Event StateChange, LoopState Loop) until it fades out
		if ( apparition ) {
			builder.set( "npc.move.motor", limen::stl::string( "path" ) ).set( "npc.move.feet", w.feet ).set( "physics.mass", 0.0f );
			builder.set( "physics.category", limen::stl::string( "loot" ) ).set( "physics.mask", limen::stl::string( "none" ) );
			builder.set( "actor.hidden", true );
			builder.behavior( "VisibilityBehavior" );
			builder.set( "visibility.shown", false ).set( "visibility.rate", 0.5f / 0.85f );
			if ( !dark.sound.empty() ) builder.set( "visibility.sound", "schema:" + dark.sound );
			builder.set( "visibility.loop", ::tagged( dark.tags, "Event StateChange, LoopState Loop" ) );
		}
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> activities;
		for ( const auto& [ activity, clip ] : w.clips ) activities[activity] = { clip };
		builder.set( "npc.activities", activities );
		builder.set( "npc.move.standing", limen::stl::string( "stand" ) ).set( "npc.move.wary", limen::stl::string( "stand" ) );
		builder.set( "npc.move.walking", limen::stl::string( "walk" ) ).set( "npc.move.running", limen::stl::string( "run" ) );
		// how it fights: one of a ranged set shoots, the rest swing, a rangedmelee one both (its swing within its `close`); its swing or its shot
		// played as its weapon has it (weapon.activities), at its weapon's rate
		const bool shoots = w.shot && w.set != "melee", swings = w.swing && ( !shoots || w.close > 0.0f );
		limen::stl::vector<limen::stl::string> weapons;
		if ( shoots ) weapons.emplace_back( FMT_FORMAT( "dark-object://shot/{}.json", w.shot ) );
		if ( swings ) weapons.emplace_back( FMT_FORMAT( "dark-object://swing/{}.json", w.swing ) );
		if ( !weapons.empty() ) {
			builder.behavior( "InventoryBehavior" );
			builder.set( "inventory.items", weapons ).set( "inventory.held", (int32_t) 0 ).set( "inventory.takes", false );
			builder.set( "attack.reach", shoots ? w.shoots : w.reach ).set( "attack.activities", limen::stl::vector<limen::stl::string>{ "attack" } );
			if ( shoots && swings ) builder.set( "attack.close", w.close );
		}
		// one that blows up: it runs at its enemy and within its reach plays its Explode once and dies, its death its blast (its corpse)
		if ( w.explodes ) builder.set( "attack.reach", w.reach ).set( "attack.dies", true ).set( "attack.activities", limen::stl::vector<limen::stl::string>{ "explode" } );
		if ( !w.muzzle.empty() ) builder.set( "npc.muzzles", limen::stl::vector<limen::NpcBehavior::Place>{ limen::NpcBehavior::Place{ w.muzzle, pod::Vector3f{} } } );
		builder.set( "attack.lost", 1.5f ).set( "attack.grace.player", 0.3f ).set( "attack.grace.other", 0.2f );
		builder.set( "search.time", 10.0f ).set( "patrol.idle", limen::stl::string( "post" ) );
		if ( w.clips.count( "flinch" ) ) builder.behavior( "FlinchBehavior" ); // (its ReceiveWound: "flinch")
		if ( !w.route.empty() ) {
			limen::stl::vector<limen::stl::string> route;
			for ( const int32_t marker : w.route ) route.emplace_back( FMT_FORMAT( "#{}", marker ) );
			builder.set( "patrol.route", route ).set( "patrol.pause", 0.0f );
		}
		wrote = true;
	}
	// what an AI performs (its watches' and signal responses' pseudo-scripts): its scenes, their steps the engine has (a play of a motion its body
	// has no clip of passed by)
	if ( ( dark.walker || dark.guard ) && !dark.scenes.empty() && !::isSet( builder, "perform.scenes" ) ) {
		limen::stl::vector<limen::PerformBehavior::Scene> scenes;
		for ( const auto& from : dark.scenes ) {
			limen::PerformBehavior::Scene scene;
			scene.name = from.name; scene.priority = from.priority; scene.again = from.again;
			scene.watch.radius = from.radius; scene.watch.height = from.height; scene.watch.at = from.at; scene.watch.least = from.least; scene.watch.most = from.most; scene.watch.self = from.self;
			for ( const auto& step : from.steps ) {
				if ( step.kind == "play" && ( step.what.empty() || step.what.starts_with( "tags:" ) ) ) continue;
				limen::PerformBehavior::Step one;
				one.kind = step.kind; one.what = step.what; one.value = step.value; one.on = step.on; one.number = step.number;
				scene.steps.emplace_back( one );
			}
			if ( !scene.steps.empty() ) scenes.emplace_back( std::move( scene ) );
		}
		if ( !scenes.empty() ) {
			builder.behavior( "PerformBehavior" );
			builder.set( "perform.scenes", scenes );
			wrote = true;
		}
	}
	// an egg (SwarmerEgg, GrubEgg, GooEgg): turned on (its tripwire's), it lets out what it hatches where it is, once (a grub, a swarm, a cloud of venom)
	if ( !dark.hatches.empty() && !::isSet( builder, "launcher.what" ) ) {
		builder.behavior( "LauncherBehavior" );
		builder.set( "launcher.what", dark.hatches ).set( "launcher.on", false ).set( "launcher.count", 0u ).set( "launcher.respawn", -1.0f ).set( "launcher.speed", 0.0f );
		if ( !dark.hatchesToo.empty() ) builder.set( "launcher.more", dark.hatchesToo );
		wrote = true;
	}
	// what can be hurt: its health, what it takes of each kind of damage (its vulnerability)
	if ( dark.vitals && !::isSet( builder, "health.health" ) ) {
		builder.behavior( "HealthBehavior" );
		builder.set( "health.health", dark.vitals->health );
		if ( dark.blood.w > 0.0f ) builder.set( "health.blood", dark.blood );
		if ( !dark.vitals->takes.empty() ) builder.set( "health.takes", dark.vitals->takes );
		// a creature's death: its motion, then its body still where it fell, in no one's way (searched when it holds things: System Shock 2's)
		if ( !dark.vitals->death.empty() ) builder.set( "health.death.animation", dark.vitals->death ).set( "health.death.solid", false );
		// one that leaves something as it dies (a robot its explosion, a turret its wreck) is gone, what it leaves where it was; blows do not break it;
		// as is a thing that breaks (a window), leaving nothing
		if ( !dark.vitals->corpses.empty() || dark.vitals->breaks ) {
			limen::stl::vector<limen::stl::string> leaves;
			for ( const int32_t corpse : dark.vitals->corpses ) leaves.emplace_back( FMT_FORMAT( "dark-object://corpse/{}.json", corpse ) );
			builder.behavior( "BreakableBehavior" );
			builder.set( "breakable.leaves", leaves ).set( "breakable.impact", false );
			if ( !dark.tags.empty() ) builder.set( "breakable.sound", ::tagged( dark.tags, "Event Death" ) ); // (an egg's pop, as its class tags have it: eggdie)
		}
		wrote = true;
	}
	// what stacks: its kind and how many it is, all of a kind one (the game's stacks have no most but its inventory's room)
	if ( dark.stack && !::isSet( builder, "item.kind" ) ) {
		builder.set( "item.kind", dark.stack->kind );
		builder.set( "item.count", (uint32_t) std::max<int32_t>( 1, dark.stack->count ) );
		builder.set( "item.stack", 9999u );
		wrote = true;
	}
	// what a use of it does, its slot's key taking it in hand (the game uses them from its inventory grid): healing 8, batteries 9
	{
		const uint32_t uses = ::rolesOf( dark.scripts );
		if ( ( uses & ( HEAL | HEAL_FULL | BATTERY ) ) && !::isSet( builder, "item.use.heal" ) && !::isSet( builder, "item.use.full" ) && !::isSet( builder, "item.use.charge" ) ) {
			if ( uses & HEAL ) builder.set( "item.use.heal", 10.0f );
			if ( uses & HEAL_FULL ) builder.set( "item.use.full", true );
			if ( uses & BATTERY ) builder.set( "item.use.charge", 1.0f );
			builder.set( "item.slot", (uint32_t) ( uses & BATTERY ? 9 : 8 ) );
			builder.set( "item.use.sound", ::tagged( dark.tags, "Event Activate" ) );
			wrote = true;
		}
		// a recharging station: a use fills the user's charged weapons
		if ( ( uses & RECHARGER ) && !::isSet( builder, "charger.weapons" ) ) {
			builder.behavior( "ChargerBehavior" );
			builder.set( "charger.weapons", true );
			builder.set( "charger.sounds.start", ::tagged( dark.tags, "Event Activate" ) );
			wrote = true;
		}
	}
	// a weapon: its settings its triggers (the second fires from the first's clip, as the game's modes share it), each bullets where its projectile hurts
	// (its others: none yet); in hand by its kind's slot (melee 1, then conventional, energy, heavy, annelid, psi); its hand model what the eye sees
	if ( dark.weapon && !::isSet( builder, "weapon.primary.kind" ) ) {
		const auto& weapon = *dark.weapon;
		builder.behavior( "WeaponBehavior" );
		builder.set( "item.slot", (uint32_t) ( weapon.melee ? 1 : std::clamp<int32_t>( weapon.type + 2, 2, 9 ) ) );
		// its hand model faces the game's forward, x, which is the engine's right: turned a quarter (as a heading of 90 degrees is)
		if ( !weapon.hand.empty() ) {
			builder.set( "item.view.model", weapon.hand );
			builder.set( "item.view.offset", weapon.offset );
			builder.set( "item.view.orientation", limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -1.5707963f ), weapon.turn ) );
			// a melee one's arm, as its motions move it (mis.cpp's arm: wound up as it is held, its swing as it is let go, whether it hits or not)
			if ( weapon.melee ) builder.set( "item.view.animations", limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>>{
				{ "idle", { "idle" } }, { "draw", { "draw" } }, { "windup", { "windup" } }, { "fire", { "fire" } } } );
			// its muzzle: its flash's vhot on the hand model (the model's node is its file's name)
			if ( weapon.muzzled ) { builder.set( "item.view.muzzle.node", limen::io::basename( weapon.hand ) ); builder.set( "item.view.muzzle.offset", weapon.muzzle ); }
		}
		builder.set( "weapon.deploy", 0.5f );
		if ( weapon.melee ) {
			// (its reach and swing are the game's code's, not its data: a crowbar's)
			builder.set( "weapon.primary.kind", limen::stl::string( "melee" ) );
			builder.set( "weapon.primary.damage", weapon.damage );
			builder.set( "weapon.primary.hurts", (uint32_t) limen::damage::CLUB );
			builder.set( "weapon.primary.range", 1.6f );
			// held, it winds up; let go, it swings (shkmelee.cpp), striking where its swing makes the weapon physical, ready again as the swing ends;
			// the eye carried 0.8 feet ahead over 0.6 s, back over 0.8 (kMoWeaponSwing, then its rest's: phmodata.c)
			builder.set( "weapon.primary.windsUp", true );
			builder.set( "weapon.primary.charge.animation", limen::stl::string( "fire" ) );
			builder.set( "weapon.primary.charge.sound", ::tagged( dark.tags, "PlyrMelee 2, PlyrMeleeSwing 1, Event Motion" ) ); // (a swing's schema: swing_wrench1)
			builder.set( "weapon.primary.charge.delay", weapon.strike );
			builder.set( "weapon.primary.rate", weapon.swing > weapon.strike ? weapon.swing - weapon.strike : 0.8f );
			builder.set( "weapon.primary.lunge.by", 0.8f * 0.3048f );
			builder.set( "weapon.primary.lunge.out", 0.6f );
			builder.set( "weapon.primary.lunge.back", 0.8f );
			// what it hits: flesh (hit_wre_flesh); the world as metal on metal (hmetmet: the station's walls; its textures' own materials are not read yet)
			builder.set( "weapon.primary.hit", ::tagged( dark.tags, "Material Flesh, Event Collision" ) );
			builder.set( "weapon.primary.hitWorld", ::tagged( dark.tags, "Material Metal, Material2 Metal, Event Collision" ) );
		}
		for ( size_t i = 0; i < weapon.settings.size() && i < 2; ++i ) {
			const auto& setting = weapon.settings[i];
			const limen::stl::string name = i ? "weapon.secondary." : "weapon.primary.";
			// the first's clip, ammo and reload: the gun's
			if ( i == 0 ) {
				if ( setting.clip > 0 ) builder.set( name + "clip", setting.clip );
				if ( !setting.ammo.empty() ) builder.set( name + "ammo", setting.ammo );
				// its other ammo, switched to in turn (AP, HE)
				if ( !setting.alternates.empty() ) { builder.set( name + "alternates", setting.alternates ); builder.set( name + "alternateDamage", setting.alternateDamage ); builder.set( name + "alternateHurts", setting.alternateHurts ); }
				if ( setting.reload > 0.0f ) builder.set( "weapon.reload", setting.reload );
			} else builder.set( name + "shares", true );
			if ( !setting.hits && !setting.projectile ) continue;
			// a burst's rounds at once; held: one a round's time
			const bool held = setting.burst < 0;
			const int32_t rounds = held ? 1 : std::max<int32_t>( 1, setting.burst );
			// one that leaves a corpse is launched (its description the game's archetype's: dark-object://<id>.json), the rest are bullets
			if ( setting.projectile ) {
				builder.set( name + "kind", limen::stl::string( "projectile" ) );
				builder.set( name + "projectile", FMT_FORMAT( "dark-object://{}.json", setting.projectile ) );
				builder.set( name + "speed", setting.speed );
			} else builder.set( name + "kind", limen::stl::string( "hitscan" ) );
			builder.set( name + "damage", setting.damage );
			if ( setting.hurts ) builder.set( name + "hurts", setting.hurts );
			builder.set( name + "bullets", (uint32_t) ( rounds * setting.pellets ) );
			builder.set( name + "uses", (uint32_t) ( rounds * setting.uses ) );
			if ( held ) builder.set( name + "automatic", true );
			builder.set( name + "rate", held && setting.held > 0.0f ? setting.held : setting.rate );
			if ( setting.pellets > 1 ) builder.set( name + "spread", 8.0f ); // (its pellets' cone is the game's code's)
			// its jolt as the view's kick (the game's moves the aim for good; this springs back, as Source's)
			if ( setting.joltMin.x != 0.0f || setting.joltMax.x != 0.0f || setting.joltMin.y != 0.0f || setting.joltMax.y != 0.0f ) {
				builder.set( name + "kick.min", pod::Vector3f{ setting.joltMin.x, setting.joltMin.y, 0.0f } );
				builder.set( name + "kick.max", pod::Vector3f{ setting.joltMax.x, setting.joltMax.y, 0.0f } );
			}
			// heard by its gun's, its projectile's and its mode's tags (fire_pistol_std: WeaponType Pistol, AmmoType Std, WeaponMode [0-1])
			const auto shot = setting.tags.empty() ? dark.tags : dark.tags.empty() ? setting.tags : dark.tags + ", " + setting.tags;
			builder.set( name + "sound", ::tagged( shot, FMT_FORMAT( "WeaponMode {}, Event Shoot", i ).c_str() ) );
			if ( !weapon.flash.empty() ) { builder.set( name + "muzzle.images", limen::stl::vector<limen::stl::string>{ weapon.flash } ); builder.set( name + "muzzle.size", weapon.flashSize ); }
		}
		builder.set( "weapon.sounds.reload", ::tagged( dark.tags, "Event Reload" ) );
		builder.set( "weapon.sounds.empty", ::tagged( dark.tags, "Event OutOfAmmo" ) );
		wrote = true;
	}

	const uint32_t roles = ::rolesOf( dark.scripts );
	const auto runs = [&]( uint32_t role ) { return ( roles & role ) != 0; };
	const auto& tags = dark.tags;
	const bool locked = dark.locked.value_or( false );
	const bool frobScript = ( dark.frob & 2 ) != 0; // FrobInfo's Script: the scripts handle the frob

	// door (RotDoor, TransDoor): a Mover, frobbed open by a StdDoor
	const bool isDoor = dark.door.has_value();
	if ( isDoor && !::isSet( builder, "mover.mode" ) ) {
		const auto& door = *dark.door;
		const pod::Vector3f local = door.axis == 0 ? pod::Vector3f{ 1, 0, 0 } : door.axis == 1 ? pod::Vector3f{ 0, 0, 1 } : pod::Vector3f{ 0, 1, 0 }; // dark's y is our z
		const pod::Vector3f axis = limen::vector::normalize( limen::quaternion::rotate( builder.draft().transform.orientation, local ) ); // parent space
		if ( door.rotating ) {
			builder.set( "mover.mode", "rotate" );
			builder.set( "mover.axis", axis );
			builder.set( "mover.angle", door.open - door.closed ); // degrees, signed by the importer
			builder.set( "mover.turnSpeed", door.speed * 180.0f / 3.14159265358979f ); // dark's is radians/s
		} else {
			builder.set( "mover.mode", "slide" );
			builder.set( "mover.direction", door.open >= door.closed ? axis : -axis );
			builder.set( "mover.distance", std::abs( door.open - door.closed ) );
			builder.set( "mover.speed", door.speed );
		}
		builder.set( "mover.position", door.status == 1 ? 1.0f : 0.0f ); // 1 open; 2-4 closing, opening, halted start shut
		builder.set( "mover.wait", -1.0f );
		builder.set( "mover.use", runs( STD_DOOR ) );
		builder.set( "mover.locked", locked );
		// its class's schema per move, by the new and old state
		const auto query = ::tagged( tags, "Event StateChange, OpenState {state}, OldOpenState {old}" );
		for ( const char* sound : { "mover.sounds.opening", "mover.sounds.open", "mover.sounds.closing", "mover.sounds.closed" } ) builder.set( sound, query );
		builder.behavior( "MoverBehavior" );
		builder.behavior( "AudioEmitterBehavior" );
		wrote = true;
	}

	// tripwire (an edge trigger, not a room's): a Trigger by TripFlags: 1 enter, 2 exit, 4 mono, 8 once, 16 invert, 32 player only; none = enter
	// on as one comes in; on leaving: on with exit, off with enter. ZeroGravRoom: RoomGrav's share of gravity (none: weightless)
	if ( dark.trigger && !::isSet( builder, "trigger.who" ) ) {
		const int32_t flags = dark.tripFlags;
		const bool gravity = runs( GRAVITY_ROOM );
		const bool enter = ( flags & 1 ) || flags == 0;
		builder.set( "trigger.who", (uint32_t) ( gravity ? 64 : ( flags & 32 ) ? 1 : ( 1 | 2 | 8 ) ) );
		builder.set( "trigger.enter", enter ? "on" : "none" );
		builder.set( "trigger.exit", ( flags & 2 ) ? "on" : enter ? "off" : "none" );
		builder.set( "trigger.mono", ( flags & 4 ) != 0 );
		builder.set( "trigger.once", ( flags & 8 ) != 0 );
		builder.set( "trigger.invert", ( flags & 16 ) != 0 );
		builder.behavior( "TriggerBehavior" );
		if ( gravity ) {
			builder.set( "gravity.scale", dark.roomGrav ? (float) *dark.roomGrav / 100.0f : 0.0f );
			builder.behavior( "GravityBehavior" );
		}
		wrote = true;
	}
	// its log (System Shock 2's): a TrapEmail's e-mail played by its signal (the traps it leads to go on), a log disc's log by a use, the disc gone
	if ( dark.log && !::isSet( builder, "log.id" ) ) {
		::logOf( builder, *dark.log );
		const bool disc = std::any_of( dark.scripts.begin(), dark.scripts.end(), []( const limen::stl::string& s ) { return limen::string::lowercase( s ) == "logdiscscript"; } );
		if ( disc ) builder.set( "log.use", true ).set( "log.take", true );
		builder.behavior( "LogBehavior" );
		wrote = true;
	}
	// TrapDestroyer, TrapTerminator: removes what it links to; DestroyAllByName: all named as its first link's target
	if ( runs( REMOVE | REMOVE_BY_NAME ) && !::isSet( builder, "remove.dynamic" ) ) {
		builder.set( "remove.dynamic", false );
		if ( !runs( REMOVE_BY_NAME ) ) builder.set( "remove.linked", true );
		else if ( !dark.links.empty() ) builder.set( "remove.targets", dark.links.front().node );
		builder.behavior( "RemoveBehavior" );
		wrote = true;
	}
	// TrapTeleport: moves what it links to onto itself
	if ( runs( TELEPORT ) && !::isSet( builder, "teleport.who" ) ) {
		builder.set( "teleport.who", "linked" );
		builder.behavior( "TeleportBehavior" );
		wrote = true;
	}

	// TerrPt (an end of TPath links): a path node; its TPath link on gives the leg's speed, the wait (pause) and the stop (path limit; none: stops)
	const auto flavoured = [&]( const limen::stl::vector<Link>& list, std::initializer_list<const char*> flavors ) -> const Link* {
		for ( const auto& link : list ) if ( ::among( link.flavor, flavors ) ) return &link;
		return nullptr;
	};
	const auto* path = flavoured( dark.links, { "TPath" } );
	if ( ( path || flavoured( dark.from, { "TPath", "TPathInit", "TPathNext" } ) ) && !::isSet( builder, "pathNode.next" ) ) {
		builder.set( "pathNode.next", "TPath" );
		builder.set( "pathNode.alternate", "" );
		if ( path ) {
			builder.set( "pathNode.speed", std::max( 0.0f, path->speed ) );
			builder.set( "pathNode.wait", std::max( 0.0f, path->pause ) );
			builder.set( "pathNode.stop", path->limit );
		}
		builder.behavior( "PathNodeBehavior" );
		wrote = true;
	}
	// lift (MovingTerrain, or a TPathInit link): leg by leg from TPathInit along TPathNext, moving from the start when active, 2 m/s unless a TPath sets a speed
	// no path (a lift's walls): none
	const auto* init = flavoured( dark.links, { "TPathInit" } );
	const auto* first = init ? init : flavoured( dark.links, { "TPathNext" } );
	if ( ( dark.movingTerrain || init ) && first && !::isSet( builder, "follower.mode" ) ) {
		builder.set( "follower.mode", "elevator" );
		builder.set( "follower.first", FMT_FORMAT( "#{}", first->object.value_or( 0 ) ) );
		builder.set( "follower.target", "TPathNext" );
		builder.set( "follower.max", 2.0f );
		builder.set( "follower.speed", dark.movingTerrain.value_or( false ) ? 2.0f : 0.0f );
		builder.set( "follower.facing", "none" );
		builder.behavior( "PathFollowerBehavior" );
		wrote = true;
	}

	// quest bit: set when sent to (TrapQBSet, TrapQuestbitSimple) or frobbed (FrobQB, a Button too)
	if ( runs( QUEST | QUEST_USE ) && !::isSet( builder, "quest.name" ) ) {
		builder.set( "quest.name", dark.questName );
		builder.set( "quest.value", dark.questValue );
		builder.set( "quest.use", runs( QUEST_USE ) && frobScript );
		builder.behavior( "QuestBitBehavior" );
		wrote = true;
	}
	// relay traps, one relay together: pass on (Toggle too, refiring at once); OnceRouter once, TrapDelay after DelayTime, TrapInverter inverted,
	// RequireAllTrap when all inputs are on, TrapQBFilter/TrapQBNegFilter by its quest bit
	if ( runs( RELAY ) && !::isSet( builder, "relay.forward" ) ) {
		builder.set( "relay.forward", true );
		builder.set( "relay.refire", "fast" );
		if ( runs( ONCE ) ) builder.set( "relay.once", true );
		if ( runs( DELAY ) ) builder.set( "relay.delay", std::max( 0.0f, dark.delay ) );
		if ( runs( INVERT ) ) builder.set( "relay.invert", true );
		if ( runs( REQUIRE_ALL ) ) builder.set( "relay.require", "all" );
		else if ( runs( REQUIRE_QUEST | REQUIRE_NOT_QUEST ) ) {
			builder.set( "relay.require", runs( REQUIRE_QUEST ) ? "quest" : "notQuest" );
			builder.set( "relay.quest", dark.questName );
		}
		builder.behavior( "RelayBehavior" );
		wrote = true;
	}

	// switched light (BaseLight, LightSoundOn): its `<name>_light` child and lightmap layer (its id); a scripted frob switches it with its class's Activate
	// LightSoundOn hums while lit: ObjSoundName's schema, else its class's Activate
	const auto& own = dark.sound;
	if ( runs( LIGHT ) && !::isSet( builder, "lightControl.lights" ) ) {
		builder.set( "lightControl.lights", "children" );
		builder.set( "lightControl.layer", dark.lightLayer >= 0 ? dark.lightLayer : dark.id ); // (the world's cells name an animated light by its index)
		if ( dark.lightLayer >= 0 ) builder.set( "lightControl.on", dark.lightOn );
		builder.set( "lightControl.use", frobScript );
		builder.set( "lightControl.sound", ::tagged( tags, "Event Activate" ) );
		builder.behavior( "LightControlBehavior" );
		if ( runs( HUM ) && !::isSet( builder, "ambientSound.sound" ) ) {
			builder.set( "ambientSound.sound", own.empty() ? ::tagged( tags, "Event Activate" ) : "schema:" + own );
			builder.set( "ambientSound.loop", "yes" );
			builder.behavior( "AmbientSoundBehavior" );
		}
		builder.behavior( "AudioEmitterBehavior" );
		wrote = true;
	}
	// AmbientHacked: volume in millibels (none: 0.2), radius (none: the game's rule for its volume); flags 1 everywhere, 4 off, 16 a song marker (skipped)
	if ( dark.ambient && !::isSet( builder, "ambientSound.sound" ) ) {
		const auto& ambient = *dark.ambient;
		if ( !( ambient.flags & 16 ) && !ambient.schema.empty() ) {
			builder.set( "ambientSound.sound", "schema:" + ambient.schema );
			builder.set( "ambientSound.on", ( ambient.flags & 4 ) == 0 );
			builder.set( "ambientSound.spatial", ( ambient.flags & 1 ) == 0 );
			builder.set( "ambientSound.volume", ambient.volume != 0.0f ? std::pow( 10.0f, ambient.volume / 2000.0f ) : 0.2f );
			if ( ambient.radius > 0.0f ) builder.set( "ambientSound.radius", ambient.radius );
			else if ( ambient.volume != 0.0f ) builder.set( "ambientSound.radius", std::max( 0.0f, 5000.0f + ambient.volume ) / 55.0f * 0.3048f );
			builder.behavior( "AmbientSoundBehavior" );
			builder.behavior( "AudioEmitterBehavior" );
			wrote = true;
		}
	}
	// sound trap (TrapSound, TrapSoundAmb): its SoundDescription link's schema, else ObjSoundName; once, everywhere, when turned on
	if ( runs( SOUND_TRAP ) && !::isSet( builder, "ambientSound.sound" ) ) {
		limen::stl::string schema;
		for ( const auto& link : dark.links ) {
			if ( !schema.empty() ) break;
			if ( link.flavor == "SoundDescription" && link.node != "UnknownSchema" ) schema = link.node;
		}
		if ( schema.empty() ) schema = own;
		if ( !schema.empty() ) {
			builder.set( "ambientSound.sound", "schema:" + schema );
			builder.set( "ambientSound.on", false );
			builder.set( "ambientSound.loop", "no" );
			builder.set( "ambientSound.spatial", false );
			builder.set( "ambientSound.volume", 0.2f );
			builder.behavior( "AmbientSoundBehavior" );
			builder.behavior( "AudioEmitterBehavior" );
			wrote = true;
		}
	}

	// TrapMessage: its UseMsg as an output when turned on or frobbed (no HUD line)
	if ( runs( MESSAGE ) && !::isSet( builder, "textMessage.text" ) ) {
		builder.set( "textMessage.text", dark.message );
		builder.set( "textMessage.use", frobScript );
		builder.behavior( "TextMessageBehavior" );
		wrote = true;
	}

	// TweqModels: a Flipbook of its models' meshes, going on at an end (loop if it wraps, else bounce), or stopping there, after one bounce if it says so
	// (killing ones stop: no model tweq of the game's kills); TrapTweq's TurnOn steps it forward and TurnOff back, the other way with negative logic
	const bool flipbook = dark.models.has_value();
	if ( flipbook && !::isSet( builder, "flipbook.models" ) ) {
		const auto& models = *dark.models;
		const bool wraps = models.animation & 4, bouncesOnce = models.animation & 8, goesOn = models.halt == 3;
		builder.set( "flipbook.models", models.meshes );
		builder.set( "flipbook.rate", models.rate );
		builder.set( "flipbook.end", goesOn ? ( wraps ? "loop" : "bounce" ) : bouncesOnce ? "return" : "stop" );
		builder.set( "flipbook.random", ( models.misc & 4 ) != 0 );
		builder.set( "flipbook.on", models.on );
		builder.set( "flipbook.reverse", models.reverse );
		builder.set( "flipbook.frame", std::max<int32_t>( 0, models.frame ) );
		if ( runs( TWEQ_TRAP ) ) builder.set( "flipbook.signals", ( models.misc & 128 ) ? "inverted" : "forward" );
		if ( runs( PICTURE ) ) builder.set( "flipbook.use", true );
		builder.behavior( "FlipbookBehavior" );
		wrote = true;
	}

	// button: momentary (BaseButton, TweqDepressable, FrobQB), toggle (TwoStateButton, TrapTweq of a tweq not read), locked (TweqLockedButton)
	// a scripted frob no script takes is a momentary button, except a door's or an AI's (its AI takes it)
	if ( ::isSet( builder, "button.mode" ) ) return wrote;
	const char* mode = nullptr;
	bool buttonLocked = locked;
	const char* press = "Event Activate";
	if ( runs( MOMENTARY ) ) mode = "momentary";
	else if ( runs( TWEQ_TRAP ) && flipbook ) return wrote;
	else if ( runs( TOGGLE ) ) mode = "toggle";
	else if ( runs( CARD ) ) {
		mode = "momentary";
		buttonLocked = !dark.locked || locked; // (no Locked: a card's is locked)
		builder.set( "button.sounds.locked", "schema:cardfail" );
	} else if ( frobScript && !isDoor && !runs( TAKES_USE ) && dark.ai.empty() ) {
		mode = "momentary";
		press = "Event StateChange";
	} else return wrote;
	builder.set( "button.mode", mode );
	builder.set( "button.sounds.press", ::tagged( tags, press ) );
	builder.set( "button.use", frobScript );
	builder.set( "button.locked", buttonLocked );
	builder.behavior( "ButtonBehavior" );
	builder.behavior( "AudioEmitterBehavior" );
	return true;
}
#endif
