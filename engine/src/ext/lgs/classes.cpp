// a Dark object as the engine's classes, at import (ext::lgs::describeClass): its door property (RotDoor, TransDoor) a Mover, its button scripts a
// Button, a frob that runs a script and that no script takes a Button of none, its relay traps a Relay, its quest bit scripts a QuestBit, its edge
// trigger's body a Trigger, its destroying and teleporting traps a Remove and a Teleport, moving terrain a lift along its TPath nodes, its switched
// lights a LightControl, its ambient and its sound traps an AmbientSound, its message trap a TextMessage; what it is linked to by SwitchLink and
// ControlDevice is told by signals. Its scripts (its own and its donors') each say what they are by one table; scripts of one class make one of it
#include <uf/config.h>
#if UF_USE_LGS
#include <uf/ext/lgs/mis.h>
#include <uf/engine/io/io.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/math/quaternion.h>

#include <algorithm>
#include <cmath>

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	bool among( const uf::stl::string& name, std::initializer_list<const char*> names ) { return std::any_of( names.begin(), names.end(), [&]( const char* n ) { return name == n; } ); }
	void listed( ext::json::Value& metadata, const char* behavior ) {
		auto& list = metadata["behaviors"];
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].is<uf::stl::string>() && list[i].as<uf::stl::string>() == behavior ) return;
		list.emplace_back( behavior );
	}
	// dark links as engine links, deduplicated: flavor is the relation, the object id under `key` the target
	ext::json::Value linked( const ext::json::Value& list, const char* key ) {
		uf::stl::vector<uf::io::Link> links;
		for ( size_t i = 0; i < list.size(); ++i ) {
			const auto& said = list[i];
			if ( !ext::json::isObject( said ) || !::at( said, key ).is_number() ) continue;
			uf::io::Link link;
			link.relation = ::at( said, "flavor" ).as<uf::stl::string>( "" );
			link.target = FMT_FORMAT( "#{}", ::at( said, key ).as<int64_t>( 0 ) );
			if ( std::find( links.begin(), links.end(), link ) == links.end() ) links.emplace_back( std::move( link ) );
		}
		return uf::io::jsonOf( links );
	}
	// a query of the schemas by its class's tags (none: by the rest alone)
	uf::stl::string tagged( const uf::stl::string& tags, const char* rest ) { return "tags:" + ( tags.empty() ? uf::stl::string( rest ) : tags + ", " + rest ); }

	// what a script makes of its object, and what it says of it
	enum Role : uint32_t {
		STD_DOOR = 1u << 0, // a frob opens or shuts its door
		MOMENTARY = 1u << 1, TOGGLE = 1u << 2, CARD = 1u << 3, // a Button (a card's: locked unless it says not)
		GRAVITY_ROOM = 1u << 4,
		REMOVE = 1u << 5, REMOVE_BY_NAME = 1u << 6, TELEPORT = 1u << 7,
		QUEST = 1u << 8, QUEST_USE = 1u << 9,
		RELAY = 1u << 10, ONCE = 1u << 11, DELAY = 1u << 12, INVERT = 1u << 13, REQUIRE_ALL = 1u << 14, REQUIRE_QUEST = 1u << 15, REQUIRE_NOT_QUEST = 1u << 16,
		LIGHT = 1u << 17, HUM = 1u << 18,
		SOUND_TRAP = 1u << 19,
		MESSAGE = 1u << 20,
		TAKES_USE = 1u << 21, // its frob is its own: no Button of none
	};
	// Dark's scripts (any case) and what each makes; one of none here is none
	struct Script { const char* name; uint32_t roles; };
	constexpr Script SCRIPTS[] = {
		{ "stddoor", STD_DOOR | TAKES_USE },
		{ "basebutton", MOMENTARY }, { "tweqbutton", MOMENTARY }, { "tweqdepressable", MOMENTARY }, { "frobqb", MOMENTARY | QUEST_USE },
		{ "twostatebutton", TOGGLE }, { "traptweq", TOGGLE }, { "tweqtrap", TOGGLE }, { "tweqable", TOGGLE },
		{ "tweqlockedbutton", CARD },
		{ "zerogravroom", GRAVITY_ROOM },
		{ "trapdestroyer", REMOVE }, { "trapdestroy", REMOVE }, { "trapterminator", REMOVE | TAKES_USE }, { "destroyallbyname", REMOVE_BY_NAME | TAKES_USE },
		{ "trapteleport", TELEPORT | TAKES_USE },
		{ "trapqbset", QUEST | RELAY }, { "trapquestbitsimple", QUEST },
		{ "relaytrap", RELAY }, { "traprouter", RELAY }, { "elevatorbutton", RELAY }, { "rerouteelevatorbutton", RELAY },
		{ "oncerouter", RELAY | ONCE }, { "trapdelay", RELAY | DELAY }, { "trapinverter", RELAY | INVERT }, { "requirealltrap", RELAY | REQUIRE_ALL },
		{ "trapqbfilter", RELAY | REQUIRE_QUEST }, { "trapqbnegfilter", RELAY | REQUIRE_NOT_QUEST },
		{ "baselight", LIGHT | TAKES_USE }, { "lightsoundon", LIGHT | HUM | TAKES_USE },
		{ "trapsound", SOUND_TRAP }, { "trapsoundamb", SOUND_TRAP },
		{ "trapmessage", MESSAGE | TAKES_USE },
	};
	// what its scripts make, together
	uint32_t rolesOf( const ext::json::Value& scripts ) {
		uint32_t roles = 0;
		if ( scripts.is_array() ) for ( size_t i = 0; i < scripts.size(); ++i ) {
			if ( !scripts[i].is<uf::stl::string>() ) continue;
			const auto name = uf::string::lowercase( scripts[i].as<uf::stl::string>() );
			for ( const auto& script : SCRIPTS ) if ( name == script.name ) roles |= script.roles;
		}
		return roles;
	}
}

bool ext::lgs::describeClass( pod::Graph& graph, pod::Node& node ) {
	if ( !uf::graph::saidOf( graph, node ).contains( "dark" ) || !ext::json::isObject( uf::graph::saidOf( graph, node )["dark"] ) ) return false;
	const ext::json::Value dark = uf::graph::saidOf( graph, node )["dark"]; // (a copy: its metadata is added to)
	if ( !::at( dark, "id" ).is_number() || ::at( dark, "is_room" ).as<bool>( false ) ) return false; // (a room's box: its room's object says it)
	auto& metadata = uf::graph::saidOf( graph, node );
	bool wrote = false;
	// what it is linked to is told by signals along these
	if ( !::at( ::at( metadata, "io" ), "signals" ).is_array() ) {
		auto& signals = metadata["io"]["signals"];
		signals = ext::json::array();
		signals.emplace_back( "SwitchLink" );
		signals.emplace_back( "ControlDevice" );
		wrote = true;
	}
	// its name (a target names it): its own; its class (a target that names no one names it): its archetype's name
	const auto named = ::at( dark, "name" ).as<uf::stl::string>( "" ), archetype = ::at( dark, "archetype" ).as<uf::stl::string>( "" );
	if ( !named.empty() && !::at( ::at( metadata, "io" ), "name" ).is_string() ) {
		metadata["io"]["name"] = named;
		wrote = true;
	}
	if ( !archetype.empty() && archetype != "Unknown" && !::at( ::at( metadata, "io" ), "kind" ).is_string() ) {
		metadata["io"]["kind"] = archetype;
		wrote = true;
	}
	// its ID (what a "#id" target names), its links (by flavour, to an object's ID, with their relation's data) and the links to it (from what may not be
	// here: RequireAll's)
	if ( ext::json::isNull( ::at( ::at( metadata, "io" ), "id" ) ) ) {
		metadata["io"]["id"] = ::at( dark, "id" );
		wrote = true;
	}
	if ( ::at( dark, "connections" ).is_array() && !::at( ::at( metadata, "io" ), "links" ).is_array() ) {
		metadata["io"]["links"] = ::linked( ::at( dark, "connections" ), "target_id" );
		wrote = true;
	}
	if ( ::at( dark, "incoming_connections" ).is_array() && !::at( ::at( metadata, "io" ), "from" ).is_array() ) {
		metadata["io"]["from"] = ::linked( ::at( dark, "incoming_connections" ), "source_id" );
		wrote = true;
	}
	const uint32_t roles = ::rolesOf( ::at( dark, "scripts" ) );
	const auto runs = [&]( uint32_t role ) { return ( roles & role ) != 0; };
	const auto tags = ::at( dark, "class_tags" ).as<uf::stl::string>( "" );
	const bool locked = ::at( dark, "locked" ).as<bool>( false );
	const int frob = ::at( ::at( dark, "frob" ), "world" ).as<int>( 0 );
	const bool frobScript = ( frob & 2 ) != 0; // (FrobInfo's Script: a frob is its scripts')

	// a door (RotDoor, TransDoor): a Mover between its two places, opened by a frob of a StdDoor
	const auto& door = ::at( dark, "door" );
	const bool isDoor = ext::json::isObject( door );
	if ( isDoor && !metadata.contains( "mover" ) ) {
		ext::json::Value mover;
		const bool rotating = ::at( door, "is_rotating" ).as<bool>( false );
		const int axisSaid = ::at( door, "axis" ).as<int>( 2 );
		const pod::Vector3f local = axisSaid == 0 ? pod::Vector3f{ 1, 0, 0 } : axisSaid == 1 ? pod::Vector3f{ 0, 0, 1 } : pod::Vector3f{ 0, 1, 0 }; // (Dark's y is our z)
		const pod::Vector3f axis = uf::vector::normalize( uf::quaternion::rotate( node.transform.orientation, local ) ); // (the door's own, in its parent's space)
		const float closed = ::at( door, "closed" ).as<float>( 0.0f ), open = ::at( door, "open" ).as<float>( rotating ? 90.0f : 0.0f );
		const float speed = ::at( door, "speed" ).as<float>( 2.0f );
		if ( rotating ) {
			mover["mode"] = "rotate";
			mover["axis"] = uf::vector::encode( axis );
			mover["angle"] = open - closed; // (degrees, turned the way its importer says)
			mover["turnSpeed"] = speed * 180.0f / 3.14159265358979f; // (radians a second)
		} else {
			mover["mode"] = "slide";
			mover["direction"] = uf::vector::encode( open >= closed ? axis : -axis );
			mover["distance"] = std::abs( open - closed );
			mover["speed"] = speed;
		}
		mover["position"] = ::at( door, "status" ).as<int>( 0 ) == 1 ? 1.0f : 0.0f; // (Dark's 1 is open; 2 to 4 are closing, opening, halted: taken as shut)
		mover["wait"] = -1.0f;
		mover["use"] = runs( STD_DOOR );
		mover["locked"] = locked;
		// the schema of its kind for each move, the state it goes to and the one it was in told
		const auto query = ::tagged( tags, "Event StateChange, OpenState {state}, OldOpenState {old}" );
		for ( const char* sound : { "opening", "open", "closing", "closed" } ) mover["sounds"][sound] = query;
		metadata["mover"] = mover;
		::listed( metadata, "MoverBehavior" );
		::listed( metadata, "AudioEmitterBehavior" );
		wrote = true;
	}

	// a tripwire (a body that is an edge trigger, not a room's): a Trigger, as its TripFlags say: 1 enter, 2 exit, 4 mono, 8 once, 16 invert, 32 the player
	// only (else what moves); none, enter. It says on as one comes in, and as one leaves on where it says exit, else off where it says enter. A gravity room
	// (ZeroGravRoom): what moves in it falls by RoomGrav's share of its gravity (none said: weightless)
	if ( ::at( ::at( metadata, "physics" ), "category" ).as<uf::stl::string>( "" ) == "trigger" && !metadata.contains( "trigger" ) ) {
		const int flags = ::at( dark, "trip_flags" ).as<int>( 0 );
		const bool gravity = runs( GRAVITY_ROOM );
		const bool enter = ( flags & 1 ) || flags == 0;
		auto& trigger = metadata["trigger"];
		trigger["who"] = gravity ? 64 : ( flags & 32 ) ? 1 : ( 1 | 2 | 8 );
		trigger["enter"] = enter ? "on" : "none";
		trigger["exit"] = ( flags & 2 ) ? "on" : enter ? "off" : "none";
		trigger["mono"] = ( flags & 4 ) != 0;
		trigger["once"] = ( flags & 8 ) != 0;
		trigger["invert"] = ( flags & 16 ) != 0;
		::listed( metadata, "TriggerBehavior" );
		if ( gravity ) {
			metadata["gravity"]["scale"] = ::at( dark, "room_grav" ).is_number() ? ::at( dark, "room_grav" ).as<float>( 0.0f ) / 100.0f : 0.0f;
			::listed( metadata, "GravityBehavior" );
		}
		wrote = true;
	}
	// a destroyer or a terminator: what its links point at is taken out as it is turned on (TrapDestroyer, TrapTerminator); all called as its first
	// link's target is (DestroyAllByName)
	if ( runs( REMOVE | REMOVE_BY_NAME ) && !metadata.contains( "remove" ) ) {
		auto& remove = metadata["remove"];
		remove["dynamic"] = false;
		const auto& links = ::at( dark, "connections" );
		if ( !runs( REMOVE_BY_NAME ) ) remove["linked"] = true;
		else if ( links.is_array() && !links.empty() ) remove["targets"] = ::at( links[0], "target_node" ).as<uf::stl::string>( "" );
		::listed( metadata, "RemoveBehavior" );
		wrote = true;
	}
	// a teleporter: what its links point at is moved to where it is as it is turned on (TrapTeleport)
	if ( runs( TELEPORT ) && !metadata.contains( "teleport" ) ) {
		metadata["teleport"]["who"] = "linked";
		::listed( metadata, "TeleportBehavior" );
		wrote = true;
	}

	// a TerrPt (an end of TPath links): a node of a path along them; the TPath link on from it says the speed of the leg from it, how long a lift waits at
	// it (its pause) and whether it stops there (its path limit; none said: it stops, a leg at a time)
	const auto& links = ::at( dark, "connections" );
	const auto flavoured = [&]( const ext::json::Value& list, std::initializer_list<const char*> flavors ) -> const ext::json::Value* {
		if ( list.is_array() ) for ( size_t i = 0; i < list.size(); ++i ) if ( ::among( ::at( list[i], "flavor" ).as<uf::stl::string>( "" ), flavors ) ) return &list[i];
		return nullptr;
	};
	const auto* path = flavoured( links, { "TPath" } );
	if ( ( path || flavoured( ::at( dark, "incoming_connections" ), { "TPath", "TPathInit", "TPathNext" } ) ) && !metadata.contains( "pathNode" ) ) {
		auto& node = metadata["pathNode"];
		node["next"] = "TPath";
		node["alternate"] = "";
		if ( path ) {
			node["speed"] = std::max( 0.0f, ::at( *path, "speed" ).as<float>( 0.0f ) );
			node["wait"] = std::max( 0.0f, ::at( *path, "pause" ).as<float>( 0.0f ) );
			node["stop"] = ::at( *path, "limit" ).as<bool>( true );
		}
		::listed( metadata, "PathNodeBehavior" );
		wrote = true;
	}
	// moving terrain (a lift: MovingTerrain, or what has a TPathInit link) on a path: from its TPathInit node a leg at a time to where its TPathNext points
	// (pointed at the next as it goes), from the start where it is active; a leg no TPath speed says is 2 m/s. One with no path (a lift's walls, attached to
	// it) is none
	const auto* init = flavoured( links, { "TPathInit" } );
	const auto* first = init ? init : flavoured( links, { "TPathNext" } );
	if ( ( ext::json::isObject( ::at( dark, "moving_terrain" ) ) || init ) && first && !metadata.contains( "follower" ) ) {
		auto& follower = metadata["follower"];
		follower["mode"] = "elevator";
		follower["first"] = FMT_FORMAT( "#{}", ::at( *first, "target_id" ).as<int32_t>( 0 ) );
		follower["target"] = "TPathNext";
		follower["max"] = 2.0f;
		follower["speed"] = ::at( ::at( dark, "moving_terrain" ), "active" ).as<bool>( false ) ? 2.0f : 0.0f;
		follower["facing"] = "none";
		::listed( metadata, "PathFollowerBehavior" );
		wrote = true;
	}

	// a quest bit: set by what it is sent (TrapQBSet, TrapQuestbitSimple) or by a frob (FrobQB, a Button too)
	if ( runs( QUEST | QUEST_USE ) && !metadata.contains( "quest" ) ) {
		auto& quest = metadata["quest"];
		quest["name"] = ::at( dark, "qb_name" ).as<uf::stl::string>( "" );
		quest["value"] = ::at( dark, "qb_value" ).as<int>( 1 );
		quest["use"] = runs( QUEST_USE ) && frobScript;
		::listed( metadata, "QuestBitBehavior" );
		wrote = true;
	}
	// a relay trap: what it is sent passed on along its links (Toggle too), at once again; once (OnceRouter), after its DelayTime (TrapDelay),
	// inverted (TrapInverter), when all that link to it are on (RequireAllTrap), while its quest bit is set or not (TrapQBFilter, TrapQBNegFilter).
	// Scripts of it together are one relay
	if ( runs( RELAY ) && !metadata.contains( "relay" ) ) {
		auto& relay = metadata["relay"];
		relay["forward"] = true;
		relay["refire"] = "fast";
		if ( runs( ONCE ) ) relay["once"] = true;
		if ( runs( DELAY ) ) relay["delay"] = std::max( 0.0f, ::at( dark, "delay_time" ).as<float>( 0.0f ) );
		if ( runs( INVERT ) ) relay["invert"] = true;
		if ( runs( REQUIRE_ALL ) ) relay["require"] = "all";
		else if ( runs( REQUIRE_QUEST | REQUIRE_NOT_QUEST ) ) {
			relay["require"] = runs( REQUIRE_QUEST ) ? "quest" : "notQuest";
			relay["quest"] = ::at( dark, "qb_name" ).as<uf::stl::string>( "" );
		}
		::listed( metadata, "RelayBehavior" );
		wrote = true;
	}

	// a switched light (BaseLight, LightSoundOn): its light (its `<name>_light` child), lit as it begins, and its lightmap layer, its id's; a frob of one
	// that runs a script switches it, sounding its kind's Activate, and tells what it is linked to which way. LightSoundOn hums while it is lit: its
	// ObjSoundName's schema, else its kind's Activate
	const int32_t id = ::at( dark, "id" ).as<int32_t>( -1 );
	const auto own = ::at( ::at( dark, "sound" ), "schema" ).as<uf::stl::string>( "" );
	const bool hums = runs( HUM );
	if ( runs( LIGHT ) && !metadata.contains( "lightControl" ) ) {
		auto& light = metadata["lightControl"];
		light["lights"] = "children";
		light["layer"] = id;
		light["use"] = frobScript;
		light["sound"] = ::tagged( tags, "Event Activate" );
		::listed( metadata, "LightControlBehavior" );
		if ( hums && !metadata.contains( "ambientSound" ) ) {
			auto& hum = metadata["ambientSound"];
			hum["sound"] = own.empty() ? ::tagged( tags, "Event Activate" ) : "schema:" + own;
			hum["loop"] = "yes";
			::listed( metadata, "AmbientSoundBehavior" );
		}
		::listed( metadata, "AudioEmitterBehavior" );
		wrote = true;
	}
	// an ambient sound (AmbientHacked): its schema, as loud as its volume says (millibels; none said: a fifth), heard to its radius (none said: as far as
	// the game's rule for its volume says); flags 1 everywhere, 4 off at first, 16 a song's marker (none). An export from before kept these as its sound's
	const auto& ambient = ext::json::isObject( ::at( dark, "ambient" ) ) ? ::at( dark, "ambient" ) : ::at( ::at( dark, "sound" ), "flags" ).is_number() ? ::at( dark, "sound" ) : ::none();
	if ( ext::json::isObject( ambient ) && !metadata.contains( "ambientSound" ) ) {
		const int flags = ::at( ambient, "flags" ).as<int>( 0 );
		const auto schema = ::at( ambient, "schema" ).as<uf::stl::string>( "" );
		if ( !( flags & 16 ) && !schema.empty() ) {
			auto& sound = metadata["ambientSound"];
			const float volume = ::at( ambient, "volume" ).as<float>( 0.0f ), radius = ::at( ambient, "radius" ).as<float>( 0.0f );
			sound["sound"] = "schema:" + schema;
			sound["on"] = ( flags & 4 ) == 0;
			sound["spatial"] = ( flags & 1 ) == 0;
			sound["volume"] = volume != 0.0f ? std::pow( 10.0f, volume / 2000.0f ) : 0.2f;
			if ( radius > 0.0f ) sound["radius"] = radius;
			else if ( volume != 0.0f ) sound["radius"] = std::max( 0.0f, 5000.0f + volume ) / 55.0f * 0.3048f;
			::listed( metadata, "AmbientSoundBehavior" );
			::listed( metadata, "AudioEmitterBehavior" );
			wrote = true;
		}
	}
	// a sound trap (TrapSound, TrapSoundAmb): what its SoundDescription link names, else its own ObjSoundName, played once everywhere as it is turned on
	if ( runs( SOUND_TRAP ) && !metadata.contains( "ambientSound" ) ) {
		uf::stl::string schema;
		const auto& said = ::at( dark, "connections" );
		if ( said.is_array() ) for ( size_t i = 0; i < said.size() && schema.empty(); ++i ) {
			if ( ::at( said[i], "flavor" ).as<uf::stl::string>( "" ) != "SoundDescription" ) continue;
			const auto named = ::at( said[i], "target_node" ).as<uf::stl::string>( "" );
			if ( named != "UnknownSchema" ) schema = named;
		}
		if ( schema.empty() ) schema = own;
		if ( !schema.empty() ) {
			auto& sound = metadata["ambientSound"];
			sound["sound"] = "schema:" + schema;
			sound["on"] = false;
			sound["loop"] = "no";
			sound["spatial"] = false;
			sound["volume"] = 0.2f;
			::listed( metadata, "AmbientSoundBehavior" );
			::listed( metadata, "AudioEmitterBehavior" );
			wrote = true;
		}
	}

	// a message trap (TrapMessage): its UseMsg, shown as it is turned on, or by a frob of it that runs a script. There is no HUD line: it is an output
	if ( runs( MESSAGE ) && !metadata.contains( "textMessage" ) ) {
		auto& message = metadata["textMessage"];
		message["text"] = ::at( dark, "message" ).as<uf::stl::string>( "" );
		message["use"] = frobScript;
		::listed( metadata, "TextMessageBehavior" );
		wrote = true;
	}

	// a button: momentary (BaseButton, TweqDepressable, FrobQB), a toggle (TwoStateButton; TrapTweq passes on what it is sent), locked (TweqLockedButton);
	// none moves (its tweq is not read). The frob of one that runs a script and that no script takes is a momentary one's, but a door's and an AI's (a
	// creature, a camera, a turret: its frob is its AI's, which tells its links nothing)
	if ( metadata.contains( "button" ) ) return wrote; // (said already)
	ext::json::Value button;
	if ( runs( MOMENTARY ) ) {
		button["mode"] = "momentary";
		button["sounds"]["press"] = ::tagged( tags, "Event Activate" );
	} else if ( runs( TOGGLE ) ) {
		button["mode"] = "toggle";
		button["sounds"]["press"] = ::tagged( tags, "Event Activate" );
	} else if ( runs( CARD ) ) {
		button["mode"] = "momentary";
		button["locked"] = !::at( dark, "locked" ).is_boolean() || locked; // (none said: a card's, locked)
		button["sounds"]["press"] = ::tagged( tags, "Event Activate" );
		button["sounds"]["locked"] = "schema:cardfail";
	} else if ( frobScript && !isDoor && !runs( TAKES_USE ) && ::at( dark, "ai" ).as<uf::stl::string>( "" ).empty() ) {
		button["mode"] = "momentary";
		button["sounds"]["press"] = ::tagged( tags, "Event StateChange" );
	} else return wrote;
	button["use"] = frobScript;
	if ( !button.contains( "locked" ) ) button["locked"] = locked;
	metadata["button"] = button;
	::listed( metadata, "ButtonBehavior" );
	::listed( metadata, "AudioEmitterBehavior" );
	return true;
}
#endif
