// a Source entity's keys as the engine's classes, at import (ext::valve::describeClass): what Source's server makes of them (doors.cpp, buttons.cpp,
// bmodels.cpp, props.cpp, func_movelinear.cpp, logicrelay.cpp, logicentities.cpp, logicauto.cpp, triggers.cpp, filters.cpp, trains.cpp, pathtrack.cpp,
// lights.cpp, dynamiclight.cpp, sound.cpp, func_break.cpp), in metres, degrees and seconds
#include <uf/config.h>
#if UF_USE_VALVE
#include <uf/ext/valve/classes.h>
#include <uf/ext/valve/common.h>
#include <uf/engine/io/io.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/math/quaternion.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
	constexpr float RAD = 3.14159265358979f / 180.0f;
	constexpr uint32_t PLAYERS = 1; // (a Trigger's `who`)
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// a key of it (Source's are any case)
	const ext::json::Value& key( const ext::json::Value& keys, const char* name ) {
		if ( !ext::json::isObject( keys ) ) return ::none();
		if ( keys.contains( name ) ) return keys[name];
		const auto lower = uf::string::lowercase( name );
		const ext::json::Value* found = nullptr;
		ext::json::forEach( keys, [&]( const uf::stl::string& k, const ext::json::Value& value ) { if ( !found && uf::string::lowercase( k ) == lower ) found = &value; } );
		return found ? *found : ::none();
	}
	bool has( const ext::json::Value& keys, const char* name ) { return !ext::json::isNull( ::key( keys, name ) ); }
	double number( const ext::json::Value& keys, const char* name, double fallback ) {
		const auto& value = ::key( keys, name );
		if ( value.is_number() ) return value.get<double>();
		if ( !value.is_string() ) return fallback;
		const auto text = value.get<uf::stl::string>();
		char* end = nullptr;
		const double read = std::strtod( text.c_str(), &end );
		return end != text.c_str() ? read : fallback;
	}
	uf::stl::string text( const ext::json::Value& keys, const char* name ) {
		const auto& value = ::key( keys, name );
		if ( value.is_string() ) return uf::string::trim( value.get<uf::stl::string>() );
		if ( value.is_number_integer() ) return FMT_FORMAT( "{}", value.get<int64_t>() );
		if ( value.is_number() ) return FMT_FORMAT( "{}", value.get<double>() );
		return "";
	}
	// three numbers of a key ("p y r")
	pod::Vector3f triple( const ext::json::Value& keys, const char* name ) {
		pod::Vector3f out = {};
		const auto said = ::text( keys, name );
		const char* at = said.c_str();
		for ( size_t i = 0; i < 3 && *at; ++i ) {
			while ( *at == ' ' || *at == ',' || *at == '\t' ) ++at;
			char* end = nullptr;
			out[i] = std::strtof( at, &end );
			if ( end == at ) break;
			at = end;
		}
		return out;
	}
	// Source's forward of angles (AngleVectors: cp cy, cp sy, -sp), in the engine's axes as a position is (impl::convertPos)
	pod::Vector3f forward( float pitch, float yaw ) {
		pitch *= RAD; yaw *= RAD;
		return uf::vector::normalize( pod::Vector3f{ -( std::sin( yaw ) * std::cos( pitch ) ), -std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ) } );
	}
	// a door's or a button's way: `movedir`, else `angle` (-1 up, -2 down, else a yaw)
	pod::Vector3f wayOf( const ext::json::Value& keys ) {
		if ( !::text( keys, "movedir" ).empty() ) { const auto pyr = ::triple( keys, "movedir" ); return ::forward( pyr.x, pyr.y ); }
		if ( ::has( keys, "angle" ) ) {
			const float angle = (float) ::number( keys, "angle", 0.0 );
			if ( angle == -1.0f ) return { 0, 1, 0 };
			if ( angle == -2.0f ) return { 0, -1, 0 };
			return ::forward( 0.0f, angle );
		}
		return ::forward( 0.0f, 0.0f );
	}
	// how far a brush goes along its way: its size along it less 2 (Source's doors.cpp, buttons.cpp) less its lip, Source's units
	float travel( const pod::Vector3f& way, const pod::Vector3f& size, float lip ) {
		const pod::Vector3f s = { std::abs( size.y ) - 2.0f, std::abs( size.z ) - 2.0f, std::abs( size.x ) - 2.0f }; // (in the engine's axes)
		return std::abs( way.x * s.x ) + std::abs( way.y * s.y ) + std::abs( way.z * s.z ) - lip;
	}
	// a turning brush's axis: Source's z, else its x (roll) or y (pitch) by a flag, in the engine's axes
	pod::Vector3f axisOf( int flags, int x, int y ) {
		pod::Vector3f axis = { 0, 0, 1 };
		if ( flags & x ) axis = { 1, 0, 0 };
		else if ( flags & y ) axis = { 0, 1, 0 };
		return impl::convertPos( axis, 1.0f );
	}
	// a sound a map names: a file under sound/, else a sound script's name
	uf::stl::string sound( const uf::stl::string& said ) {
		size_t at = 0;
		while ( at < said.size() && uf::stl::string( "*#@<>^)($?!~%&}" ).find( said[at] ) != uf::stl::string::npos ) ++at;
		const auto name = uf::string::trim( said.substr( at ) );
		if ( name.empty() ) return "";
		const auto lower = uf::string::lowercase( name );
		if ( lower.ends_with( ".wav" ) || lower.ends_with( ".mp3" ) || lower.ends_with( ".ogg" ) ) return "valve://sound/" + uf::string::replace( lower, "\\", "/" );
		return "script:" + name;
	}
	uf::stl::string buttonSound( int index ) { return index > 0 ? FMT_FORMAT( "script:Buttons.snd{}", index ) : uf::stl::string(); }
	// a name in a list, once
	void once( ext::json::Value& list, const uf::stl::string& name ) {
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].is<uf::stl::string>() && list[i].as<uf::stl::string>() == name ) return;
		list.emplace_back( name );
	}
	void listed( ext::json::Value& metadata, const char* behavior ) { ::once( metadata["behaviors"], behavior ); }
	// a sound said (none: not written)
	void put( ext::json::Value& table, const char* name, const uf::stl::string& ref ) { if ( !ref.empty() ) table[name] = ref; }
	bool sounds( const ext::json::Value& table ) {
		bool any = false;
		if ( ext::json::isObject( table ) ) ext::json::forEach( table, [&]( const uf::stl::string&, const ext::json::Value& value ) { any = any || ( value.is_string() && !value.get<uf::stl::string>().empty() ); } );
		return any;
	}
	// a box of its brush model, in metres about its origin (the model's bounds are its brushes')
	void boxed( ext::json::Value& physics, const pod::AABB& bounds ) {
		const pod::Vector3f half = ( bounds.max - bounds.min ) * 0.5f;
		const pod::Vector3f extent = impl::convertPos( { std::max( half.x, 0.0f ), std::max( half.y, 0.0f ), std::max( half.z, 0.0f ) } );
		physics["type"] = "bounding box";
		physics["center"] = uf::vector::encode( impl::convertPos( ( bounds.min + bounds.max ) * 0.5f ) );
		physics["extent"] = uf::vector::encode( pod::Vector3f{ std::abs( extent.x ), std::abs( extent.y ), std::abs( extent.z ) } );
	}
	// a brush that moves pushes what it meets: massless, a box of its brush model (none said: of its mesh)
	void moving( ext::json::Value& metadata, const pod::AABB* bounds ) {
		if ( ext::json::isObject( metadata["physics"] ) ) return;
		metadata["physics"]["type"] = "bounding box";
		metadata["physics"]["mass"] = 0;
		if ( bounds ) ::boxed( metadata["physics"], *bounds );
	}
	// a func_breakable's break sound by its material (Source's Die: glass, wood, metal, flesh, cinder block, ceiling tile, computer, unbreakable glass, rocks,
	// web, none)
	uf::stl::string breakSound( int material ) {
		static const char* const SOUNDS[] = { "Breakable.Glass", "Breakable.Crate", "Breakable.Metal", "Breakable.Flesh", "Breakable.Concrete", "Breakable.Ceiling", "Breakable.Computer", "", "Breakable.Concrete", "Breakable.Flesh", "" };
		return 0 <= material && material < (int) ( sizeof( SOUNDS ) / sizeof( *SOUNDS ) ) && *SOUNDS[material] ? uf::stl::string( "script:" ) + SOUNDS[material] : uf::stl::string();
	}
	// a brush that stays: its mesh, else (it has no faces: of nodraw) a box of its brush model
	void standing( pod::Graph& graph, pod::Node& node, const pod::AABB* bounds, const char* category ) {
		auto& physics = uf::graph::saidOf( graph, node )["physics"];
		if ( ext::json::isObject( physics ) ) return;
		if ( node.mesh < 0 && bounds ) ::boxed( physics, *bounds );
		else physics["type"] = "mesh";
		physics["category"] = category;
	}
	// what a func_door's keys say alike of every door: when it comes back, what opens it, its sounds
	void doorKeys( const ext::json::Value& keys, ext::json::Value& mover, int flags ) {
		float wait = (float) ::number( keys, "wait", 4.0 );
		if ( flags & 32 ) wait = -1.0f; // (a toggle: it stays)
		mover["wait"] = wait;
		mover["use"] = ( flags & 256 ) != 0;
		mover["touch"] = ( flags & 1024 ) != 0;
		mover["npcs"] = ( flags & 512 ) == 0;
		mover["locked"] = ( flags & 2048 ) != 0;
		mover["blockDamage"] = (float) ::number( keys, "dmg", 0.0 );
		mover["forceClosed"] = ::number( keys, "forceclosed", 0.0 ) != 0.0;
		mover["loopSound"] = ::number( keys, "loopmovesound", 0.0 ) != 0.0;
		if ( flags & 4096 ) return; // (silent)
		const auto moves = ::sound( ::text( keys, "noise1" ) ), stops = ::sound( ::text( keys, "noise2" ) );
		const auto closes = ::sound( ::text( keys, "startclosesound" ) ), shuts = ::sound( ::text( keys, "closesound" ) );
		ext::json::Value sounds = ext::json::object();
		::put( sounds, "opening", moves );
		::put( sounds, "open", stops );
		::put( sounds, "closing", closes.empty() ? moves : closes );
		::put( sounds, "closed", shuts.empty() ? stops : shuts );
		::put( sounds, "locked", ::sound( ::text( keys, "locked_sound" ) ) );
		::put( sounds, "unlocked", ::sound( ::text( keys, "unlocked_sound" ) ) );
		if ( !sounds.empty() ) mover["sounds"] = sounds;
	}
	// what a button's keys say (func_button, func_rot_button)
	void buttonKeys( const ext::json::Value& keys, ext::json::Value& button, int flags, bool used ) {
		float wait = (float) ::number( keys, "wait", 1.0 );
		if ( wait == 0.0f ) wait = 1.0f;
		button["mode"] = ( flags & 32 ) ? "toggle" : "momentary";
		button["wait"] = wait;
		button["use"] = used;
		button["touch"] = ( flags & 256 ) != 0;
		button["damage"] = ( flags & 512 ) != 0;
		button["locked"] = ( flags & 2048 ) != 0;
		ext::json::Value sounds = ext::json::object();
		::put( sounds, "press", ::buttonSound( (int) ::number( keys, "sounds", 0.0 ) ) );
		::put( sounds, "locked", ::buttonSound( (int) ::number( keys, "locked_sound", 0.0 ) ) );
		::put( sounds, "unlocked", ::buttonSound( (int) ::number( keys, "unlocked_sound", 0.0 ) ) );
		if ( !sounds.empty() ) button["sounds"] = sounds;
	}
	// what touches a trigger, as its flags say (1 players, 2 npcs, 4 pushables and 8 physics: what has a body with mass, 64 all; none: `otherwise`)
	uint32_t whoOf( int flags, uint32_t otherwise ) {
		uint32_t who = (uint32_t) flags & ( 1 | 2 | 64 );
		if ( flags & ( 4 | 8 ) ) who |= 8;
		return who ? who : otherwise;
	}
	// a trigger brush: a Trigger of its keys, its body a box of its brush model (whether it has faces or not), passed through
	void triggered( ext::json::Value& metadata, const ext::json::Value& keys, int flags, const pod::AABB* bounds, uint32_t who ) {
		auto& trigger = metadata["trigger"];
		trigger["enabled"] = ::number( keys, "StartDisabled", 0.0 ) == 0.0;
		trigger["who"] = who;
		const auto filter = ::text( keys, "filtername" );
		if ( !filter.empty() ) trigger["filter"] = filter;
		::listed( metadata, "TriggerBehavior" );
		if ( ext::json::isObject( metadata["physics"] ) ) return;
		auto& physics = metadata["physics"];
		if ( bounds ) ::boxed( physics, *bounds );
		else physics["type"] = "bounding box"; // (of its mesh)
		physics["mass"] = 0;
		physics["category"] = "trigger";
	}
}

bool ext::valve::describesClass( const uf::stl::string& classname ) {
	return classname == "func_door" || classname == "func_door_rotating" || classname == "prop_door_rotating" || classname == "func_movelinear" || classname == "func_water_analog"
		|| classname == "func_button" || classname == "func_rot_button" || classname == "func_rotating" || classname == "func_brush" || classname == "func_wall_toggle"
		|| classname == "logic_relay" || classname == "logic_timer" || classname == "math_counter" || classname == "logic_case" || classname == "logic_auto"
		|| classname.starts_with( "trigger_" ) || classname == "filter_activator_name" || classname == "filter_activator_class" || classname == "filter_multi"
		|| classname == "func_tracktrain" || classname == "func_train" || classname == "path_track" || classname == "path_corner"
		|| classname == "light" || classname == "light_spot" || classname == "light_dynamic" || classname == "light_environment" || classname == "ambient_generic"
		|| classname == "func_breakable" || classname.starts_with( "prop_physics" );
}

bool ext::valve::describeClass( pod::Graph& graph, pod::Node& node, const pod::AABB* bounds, bool touched ) {
	if ( !uf::graph::saidOf( graph, node ).contains( "valve" ) || !ext::json::isObject( uf::graph::saidOf( graph, node )["valve"] ) ) return false;
	const ext::json::Value keys = uf::graph::saidOf( graph, node )["valve"]; // (a copy: its metadata is added to)
	const auto classname = ::text( keys, "classname" );
	if ( !describesClass( classname ) && !touched ) return false;
	auto& metadata = uf::graph::saidOf( graph, node );
	const int flags = (int) ::number( keys, "spawnflags", 0.0 );
	const float units = impl::sourceToMeters;
	const pod::Vector3f extent = bounds ? bounds->max - bounds->min : pod::Vector3f{};
	const pod::Vector3f* size = bounds ? &extent : NULL;

	// a light that is switched or runs a pattern (named, of a style, patterned, or dark at first; the sun only where it is switched): its pattern a style's
	// letters (1 to 12, the engine's own as its lightmaps' are; else its `pattern`, else its default style's), its lightmap layer its style where that is
	// 32 or more (a named light's). A light_dynamic starts lit (its flag 1 is not the light's `Initially Dark`: it lights no world) and is in no lightmap
	if ( classname == "light" || classname == "light_spot" || classname == "light_dynamic" || classname == "light_environment" ) {
		const bool dynamic = classname == "light_dynamic";
		const int style = (int) ::number( keys, "style", 0.0 );
		const auto pattern = uf::string::lowercase( ::text( keys, "pattern" ) );
		const bool dark = !dynamic && ( flags & 1 );
		if ( classname == "light_environment" ? style < 32 : ( ::text( keys, "targetname" ).empty() && style == 0 && pattern.empty() && !dark ) ) return false;
		auto& control = metadata["lightControl"];
		control["on"] = !dark;
		uf::stl::string letters = pattern;
		if ( letters.empty() ) letters = uf::lightmap::pattern( style >= 32 ? (int) ::number( keys, "defaultstyle", 0.0 ) : style );
		control["pattern"] = letters.empty() ? uf::stl::string( "m" ) : letters;
		if ( style >= 32 && !dynamic ) control["layer"] = style;
		::listed( metadata, "LightControlBehavior" );
		return true;
	}
	// a sound of a place: a file under sound/ or a sound script, as loud as its `health` (0 to 10), as high as its `pitch` (100 as it is), heard to its
	// radius; flags 1 everywhere, 16 silent at first, 32 not looped (played once each time it is told, never at the start: Source's starts only what loops)
	if ( classname == "ambient_generic" ) {
		auto& ambient = metadata["ambientSound"];
		const bool once = ( flags & 32 ) != 0;
		ambient["sound"] = ::sound( ::text( keys, "message" ) );
		ambient["on"] = !( flags & 16 ) && !once;
		ambient["loop"] = once ? "no" : "auto";
		ambient["spatial"] = ( flags & 1 ) == 0;
		ambient["volume"] = std::clamp( (float) ::number( keys, "health", 10.0 ) / 10.0f, 0.0f, 1.0f );
		ambient["pitch"] = std::clamp( (float) ::number( keys, "pitch", 100.0 ), 1.0f, 255.0f ) / 100.0f;
		ambient["radius"] = std::max( 0.0f, (float) ::number( keys, "radius", 1250.0 ) ) * units;
		ambient["fade"] = uf::vector::encode( pod::Vector2f{ std::clamp( (float) ::number( keys, "fadein", 0.0 ), 0.0f, 100.0f ), std::clamp( (float) ::number( keys, "fadeout", 0.0 ), 0.0f, 100.0f ) } );
		ambient["volumeUnits"] = 0.1f;
		ambient["pitchUnits"] = 0.01f;
		::listed( metadata, "AmbientSoundBehavior" );
		::listed( metadata, "AudioEmitterBehavior" );
		return true;
	}
	// what breaks: its health (none, or 1: only by its Break), hurt by impacts (not with 0x400; with 0x200 the first breaks it) scaled by `physdamagescale`,
	// its material's sound as it breaks; a prop of the physics that says its health (its model's prop data is not read), at Source's prop scale, silent
	if ( classname == "func_breakable" || classname.starts_with( "prop_physics" ) ) {
		const bool prop = classname != "func_breakable";
		const float health = std::max( 0.0f, (float) ::number( keys, "health", 0.0 ) );
		if ( prop && health <= 0.0f ) return false;
		const bool triggered = !prop && ( flags & 1 );
		auto& breakable = metadata["breakable"];
		breakable["impact"] = !triggered && !( flags & 0x400 );
		breakable["immediate"] = !prop && ( flags & 0x200 );
		const double scale = ::number( keys, "physdamagescale", prop ? 0.1 : 1.0 );
		breakable["scale"] = (float) ( scale == 0.0 ? 1.0 : scale );
		const auto sound = prop ? uf::stl::string() : ::breakSound( (int) ::number( keys, "material", 0.0 ) );
		if ( !sound.empty() ) breakable["sound"] = sound;
		metadata["health"]["health"] = triggered ? 0.0f : health;
		::listed( metadata, "HealthBehavior" );
		::listed( metadata, "BreakableBehavior" );
		::listed( metadata, "AudioEmitterBehavior" );
		if ( !prop ) ::standing( graph, node, bounds, "static" );
		return true;
	}

	// a brush that slides between two places: func_door, func_movelinear, func_water_analog
	if ( classname == "func_door" || classname == "func_movelinear" || classname == "func_water_analog" ) {
		auto& mover = metadata["mover"];
		const auto way = ::wayOf( keys );
		mover["mode"] = "slide";
		mover["direction"] = uf::vector::encode( way );
		mover["units"] = units;
		float distance = -1.0f; // (not known: measured from its body)
		if ( classname == "func_door" ) {
			const float lip = (float) ::number( keys, "lip", 0.0 );
			mover["lip"] = lip * units;
			if ( size ) distance = std::max( 0.0f, ::travel( way, *size, lip ) ) * units;
			mover["speed"] = (float) ( ::number( keys, "speed", 100.0 ) == 0.0 ? 100.0 : ::number( keys, "speed", 100.0 ) ) * units;
			::doorKeys( keys, mover, flags );
			// one that starts open is put there (its map has it shut)
			if ( ( ::number( keys, "spawnpos", 0.0 ) == 1.0 || ( flags & 1 ) ) && distance > 0.0f ) {
				node.transform.position += way * distance;
				mover["position"] = 1.0f;
			}
		} else {
			// (where its map has it is `startposition` of the way)
			distance = (float) ::number( keys, "movedistance", 100.0 ) * units;
			mover["speed"] = (float) ::number( keys, "speed", 100.0 ) * units;
			mover["position"] = std::clamp( (float) ::number( keys, "startposition", 0.0 ), 0.0f, 1.0f );
			mover["wait"] = -1.0f;
			mover["use"] = false;
			mover["blockDamage"] = (float) ::number( keys, "BlockDamage", 0.0 );
			const auto starts = ::sound( ::text( keys, "StartSound" ) ), stops = ::sound( ::text( keys, "StopSound" ) );
			ext::json::Value sounds = ext::json::object();
			::put( sounds, "opening", starts ); ::put( sounds, "closing", starts );
			::put( sounds, "open", stops ); ::put( sounds, "closed", stops );
			if ( !sounds.empty() ) mover["sounds"] = sounds;
		}
		if ( distance >= 0.0f ) mover["distance"] = distance;
		::listed( metadata, "MoverBehavior" );
		if ( classname != "func_water_analog" ) ::moving( metadata, bounds ); // (water is a volume)
	}
	// a brush that turns about its origin between two facings
	else if ( classname == "func_door_rotating" ) {
		auto& mover = metadata["mover"];
		const auto axis = ::axisOf( flags, 64, 128 );
		// (Source turns the other way about the axis made the engine's: its axes are mirrored)
		float angle = -(float) ::number( keys, "distance", 90.0 );
		if ( flags & 2 ) angle = -angle;
		mover["mode"] = "rotate";
		mover["axis"] = uf::vector::encode( axis );
		mover["turnSpeed"] = (float) ( ::number( keys, "speed", 100.0 ) == 0.0 ? 100.0 : ::number( keys, "speed", 100.0 ) );
		mover["swing"] = ( flags & 16 ) ? "fixed" : "away";
		mover["units"] = units;
		::doorKeys( keys, mover, flags );
		// one that starts open turns back to where its map has it (Source swaps its two facings)
		if ( flags & 1 ) {
			node.transform.orientation = uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::axisAngle( axis, angle * RAD ), node.transform.orientation ) );
			angle = -angle;
		}
		mover["angle"] = angle;
		::listed( metadata, "MoverBehavior" );
		::moving( metadata, bounds );
	}
	// a model's door, hinged at its origin about its own up
	else if ( classname == "prop_door_rotating" ) {
		auto& mover = metadata["mover"];
		const auto axis = uf::vector::normalize( uf::quaternion::rotate( node.transform.orientation, pod::Vector3f{ 0, 1, 0 } ) );
		const float distance = (float) ::number( keys, "distance", 90.0 );
		const int opendir = (int) ::number( keys, "opendir", 0.0 );
		float angle = opendir == 2 ? distance : -distance;
		mover["mode"] = "rotate";
		mover["axis"] = uf::vector::encode( axis );
		mover["turnSpeed"] = (float) ::number( keys, "speed", 100.0 );
		mover["wait"] = (float) ::number( keys, "returndelay", -1.0 );
		mover["swing"] = opendir == 0 ? "away" : "fixed";
		mover["use"] = ( flags & 32768 ) == 0;
		mover["locked"] = ( flags & 2048 ) != 0;
		mover["forceClosed"] = ::number( keys, "forceclosed", 0.0 ) != 0.0;
		mover["blockDamage"] = (float) ::number( keys, "dmg", 0.0 );
		mover["units"] = units;
		// (none said: the stock door's, its hardware's are its model's and not read)
		const auto said = [&]( const char* name, const char* otherwise ) { const auto s = ::sound( ::text( keys, name ) ); return s.empty() ? uf::stl::string( otherwise ) : s; };
		ext::json::Value sounds = ext::json::object();
		::put( sounds, "opening", said( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		::put( sounds, "closing", said( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		::put( sounds, "open", said( "soundopenoverride", "" ) );
		::put( sounds, "closed", said( "soundcloseoverride", "valve://sound/doors/default_stop.wav" ) );
		::put( sounds, "locked", said( "soundlockedoverride", "valve://sound/doors/default_locked.wav" ) );
		::put( sounds, "unlocked", said( "soundunlockedoverride", "" ) );
		mover["sounds"] = sounds;
		// one that starts open (forward, back) is put there
		const int spawnpos = (int) ::number( keys, "spawnpos", 0.0 );
		if ( spawnpos == 1 || spawnpos == 2 ) {
			if ( spawnpos == 2 ) angle = -angle;
			node.transform.orientation = uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::axisAngle( axis, angle * RAD ), node.transform.orientation ) );
			mover["position"] = 1.0f;
		}
		mover["angle"] = angle;
		::listed( metadata, "MoverBehavior" ); // (its body is a prop's: its model's)
		metadata["holdable"] = false;
	}
	// a pressed brush, sliding or turning (none: Don't move)
	else if ( classname == "func_button" || classname == "func_rot_button" ) {
		auto& button = metadata["button"];
		const bool rotating = classname == "func_rot_button";
		::buttonKeys( keys, button, flags, rotating || ( flags & 1024 ) != 0 ); // (a func_button is used only with its flag; a lever always)
		double speed = ::number( keys, "speed", 40.0 );
		if ( speed == 0.0 ) speed = 40.0;
		bool moves = rotating || !( flags & 1 );
		ext::json::Value mover;
		mover["wait"] = -1.0f; // (its button brings it back)
		mover["use"] = false;
		mover["npcs"] = false;
		mover["units"] = units;
		if ( rotating ) {
			float angle = -(float) ::number( keys, "distance", 90.0 );
			if ( flags & 2 ) angle = -angle;
			mover["mode"] = "rotate";
			mover["axis"] = uf::vector::encode( ::axisOf( flags, 64, 128 ) );
			mover["angle"] = angle;
			mover["turnSpeed"] = (float) speed;
		} else if ( moves ) {
			const auto way = ::wayOf( keys );
			double lip = ::number( keys, "lip", 0.0 );
			if ( lip == 0.0 ) lip = 4.0;
			mover["mode"] = "slide";
			mover["direction"] = uf::vector::encode( way );
			mover["lip"] = (float) lip * units;
			mover["speed"] = (float) speed * units;
			if ( size ) {
				const float distance = ::travel( way, *size, (float) lip );
				if ( distance < 1.0f ) moves = false; // (less than a unit: it does not move)
				else mover["distance"] = distance * units;
			}
		}
		if ( moves ) {
			metadata["mover"] = mover;
			::listed( metadata, "MoverBehavior" );
		}
		::listed( metadata, "ButtonBehavior" );
		::moving( metadata, bounds );
	}
	// a brush that spins
	else if ( classname == "func_rotating" ) {
		auto& rotator = metadata["rotator"];
		rotator["axis"] = uf::vector::encode( ::axisOf( flags, 4, 8 ) );
		rotator["speed"] = (float) ::number( keys, "maxspeed", 100.0 );
		rotator["on"] = ( flags & 1 ) != 0;
		rotator["reverse"] = ( flags & 2 ) != 0;
		// (to full speed a fifth of it a tenth of a second times its friction, with Acc/Dcc)
		double friction = ::number( keys, "fanfriction", 20.0 ) / 100.0;
		if ( friction <= 0.0 ) friction = 1.0;
		rotator["spinUp"] = ( flags & 16 ) ? (float) ( 0.5 / friction ) : 0.0f;
		rotator["blockDamage"] = (float) ::number( keys, "dmg", 0.0 );
		const auto sound = ::sound( ::text( keys, "message" ) );
		if ( !sound.empty() ) rotator["sound"] = sound;
		::listed( metadata, "RotatorBehavior" );
		if ( !sound.empty() ) ::listed( metadata, "AudioEmitterBehavior" );
		::standing( graph, node, bounds, ( flags & 64 ) ? "trigger" : "static" ); // (64: not solid)
	}
	// a brush that is turned off and on
	else if ( classname == "func_brush" || classname == "func_wall_toggle" ) {
		auto& brush = metadata["brush"];
		if ( classname == "func_brush" ) {
			brush["enabled"] = ::number( keys, "StartDisabled", 0.0 ) == 0.0;
			const int solidity = (int) ::number( keys, "Solidity", 0.0 );
			brush["solidity"] = solidity == 1 ? "never" : solidity == 2 ? "always" : "normal";
		} else brush["enabled"] = ( flags & 1 ) == 0;
		::listed( metadata, "BrushBehavior" );
		::standing( graph, node, bounds, "static" );
	}
	// what passes on what it is told: once (1: Source removes it), at once again (2: else not until its last output is out)
	else if ( classname == "logic_relay" ) {
		auto& relay = metadata["relay"];
		relay["enabled"] = ::number( keys, "StartDisabled", 0.0 ) == 0.0;
		relay["once"] = ( flags & 1 ) != 0;
		relay["refire"] = ( flags & 2 ) ? "fast" : "wait";
		::listed( metadata, "RelayBehavior" );
	}
	// OnTimer every RefireTime (Source's least is a hundredth), or a pick between its bounds; 1: High and Low by turns
	else if ( classname == "logic_timer" ) {
		auto& timer = metadata["timer"];
		timer["enabled"] = ::number( keys, "StartDisabled", 0.0 ) == 0.0;
		timer["interval"] = std::max( 0.01f, (float) ::number( keys, "RefireTime", 0.0 ) );
		if ( ::number( keys, "UseRandomTime", 0.0 ) != 0.0 ) timer["random"] = uf::vector::encode( pod::Vector2f{ (float) ::number( keys, "LowerRandomBound", 0.0 ), (float) ::number( keys, "UpperRandomBound", 0.0 ) } );
		timer["oscillate"] = ( flags & 1 ) != 0;
		::listed( metadata, "TimerBehavior" );
	}
	// a number between its bounds, starting where it says (Source reads it as a whole number)
	else if ( classname == "math_counter" ) {
		auto& counter = metadata["counter"];
		counter["value"] = (float) (int) ::number( keys, "startvalue", 0.0 );
		counter["min"] = (float) ::number( keys, "min", 0.0 );
		counter["max"] = (float) ::number( keys, "max", 0.0 );
		counter["enabled"] = ::number( keys, "StartDisabled", 0.0 ) == 0.0;
		::listed( metadata, "CounterBehavior" );
	}
	// its values, Case01 to Case16 (as far as the last it says: one it does not say is none)
	else if ( classname == "logic_case" ) {
		uf::stl::vector<uf::stl::string> cases;
		for ( int i = 1; i <= 16; ++i ) {
			const auto value = ::text( keys, FMT_FORMAT( "Case{:02}", i ).c_str() );
			if ( value.empty() ) continue;
			cases.resize( i );
			cases[i - 1] = value;
		}
		auto& said = metadata["case"]["cases"];
		said = ext::json::array();
		for ( const auto& value : cases ) said.emplace_back( value );
		::listed( metadata, "CaseBehavior" );
	}
	// the map's start: 1, gone once it has fired
	else if ( classname == "logic_auto" ) {
		auto& start = metadata["auto"];
		start["remove"] = ( flags & 1 ) != 0;
		const auto global = ::text( keys, "globalstate" );
		if ( !global.empty() ) start["globalState"] = global;
		::listed( metadata, "AutoBehavior" );
	}
	// what touches it more than once, after a wait (0: Source's 0.2; less than 0: once)
	else if ( classname == "trigger_multiple" || classname == "trigger_once" ) {
		::triggered( metadata, keys, flags, bounds, ::whoOf( flags, 0 ) );
		const float wait = (float) ::number( keys, "wait", 0.0 );
		if ( classname == "trigger_once" || wait < 0.0f ) metadata["trigger"]["once"] = true;
		else metadata["trigger"]["wait"] = wait == 0.0f ? 0.2f : wait;
	}
	// damage to what is in it (a second's worth each second, by halves), its kind and cap
	else if ( classname == "trigger_hurt" ) {
		::triggered( metadata, keys, flags, bounds, ::whoOf( flags, 0 ) );
		auto& hurt = metadata["hurt"];
		hurt["damage"] = (float) ::number( keys, "damage", 10.0 );
		hurt["cap"] = (float) ::number( keys, "damagecap", 20.0 );
		hurt["kind"] = (uint32_t) ::number( keys, "damagetype", 0.0 );
		::listed( metadata, "HurtBehavior" );
	}
	// what is in it goes its way (`pushdir`, angles in the world: in its own space) at its speed (0: Source's 100)
	else if ( classname == "trigger_push" ) {
		::triggered( metadata, keys, flags, bounds, ::whoOf( flags, 0 ) );
		auto& push = metadata["push"];
		const auto pyr = ::triple( keys, "pushdir" );
		const auto way = uf::quaternion::rotate( uf::quaternion::inverse( node.transform.orientation ), ::forward( pyr.x, pyr.y ) );
		push["direction"] = uf::vector::encode( way );
		const double speed = ::number( keys, "speed", 100.0 );
		push["speed"] = (float) ( speed == 0.0 ? 100.0 : speed ) * units;
		::listed( metadata, "PushBehavior" );
	}
	// what comes into it is moved to its target (kept where it was from its landmark; 32: its facing kept)
	else if ( classname == "trigger_teleport" ) {
		::triggered( metadata, keys, flags, bounds, ::whoOf( flags, 0 ) );
		auto& teleport = metadata["teleport"];
		teleport["destination"] = ::text( keys, "target" );
		const auto landmark = ::text( keys, "landmark" );
		if ( !landmark.empty() ) teleport["landmark"] = landmark;
		teleport["orient"] = ( flags & 32 ) == 0;
		::listed( metadata, "TeleportBehavior" );
	}
	// what comes into it is taken out (what its flags and filter let in; never the player)
	else if ( classname == "trigger_remove" ) {
		::triggered( metadata, keys, flags, bounds, ::whoOf( flags, 0 ) );
		metadata["remove"]["dynamic"] = false;
		::listed( metadata, "RemoveBehavior" );
	}
	// the player who comes in falls by the world's gravity times its own, and still does as it leaves
	else if ( classname == "trigger_gravity" ) {
		::triggered( metadata, keys, flags, bounds, ::PLAYERS );
		auto& gravity = metadata["gravity"];
		gravity["scale"] = (float) ::number( keys, "gravity", 1.0 );
		gravity["keep"] = true;
		::listed( metadata, "GravityBehavior" );
	}
	// any other trigger: its outputs (the player's where its flags say none: what Source's own touch takes)
	else if ( classname.starts_with( "trigger_" ) ) ::triggered( metadata, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	// what is let in by name, by class, by other filters (any of them: FilterType 1); Negated (a number: the words Hammer writes are 0)
	else if ( classname == "filter_activator_name" || classname == "filter_activator_class" || classname == "filter_multi" ) {
		auto& filter = metadata["filter"];
		const auto said = [&]( const char* key, const char* into ) { const auto v = ::text( keys, key ); if ( !v.empty() ) filter[into].emplace_back( v ); };
		if ( classname == "filter_activator_name" ) said( "filtername", "names" );
		else if ( classname == "filter_activator_class" ) said( "filterclass", "classes" );
		else {
			for ( int i = 1; i <= 5; ++i ) said( FMT_FORMAT( "Filter{:02}", i ).c_str(), "members" );
			filter["any"] = ::number( keys, "FilterType", 0.0 ) == 1.0;
		}
		filter["negate"] = ::number( keys, "Negated", 0.0 ) != 0.0;
		::listed( metadata, "FilterBehavior" );
	}
	// a train on its track (`speed` the one it starts at, `startspeed` its most: else its speed, else 100), its origin `height` over the track, facing a point
	// `wheels` on (orientationtype 0 never after it is put on, 2 and 3 its tracks' ways blended, 3 eased), its tracks' speeds blended (velocitytype); flags
	// 1 no pitch, 2 not driven (it takes its tracks' speeds), 8 not solid, 16 never turned
	else if ( classname == "func_tracktrain" ) {
		auto& follower = metadata["follower"];
		const double speed = ::number( keys, "speed", 0.0 );
		double most = ::number( keys, "startspeed", 0.0 );
		if ( most == 0.0 ) most = speed != 0.0 ? std::abs( speed ) : 100.0;
		double wheels = ::number( keys, "wheels", 0.0 );
		if ( wheels <= 0.0 ) wheels = 100.0;
		const int orientation = (int) ::number( keys, "orientationtype", 1.0 ), velocity = (int) ::number( keys, "velocitytype", 0.0 );
		follower["mode"] = "track";
		follower["first"] = ::text( keys, "target" );
		follower["speed"] = (float) speed * units;
		follower["max"] = (float) most * units;
		follower["offset"] = uf::vector::encode( pod::Vector3f{ 0, (float) ::number( keys, "height", 0.0 ) * units, 0 } );
		follower["wheels"] = (float) wheels * units;
		follower["facing"] = orientation == 0 ? "none" : orientation == 2 ? "blend" : orientation == 3 ? "eased" : "ahead";
		follower["blend"] = velocity == 1 ? "linear" : velocity == 2 ? "eased" : "none";
		follower["pitch"] = ( flags & 1 ) == 0;
		follower["driven"] = ( flags & 2 ) == 0;
		follower["fixed"] = ( flags & 16 ) != 0;
		follower["bank"] = (float) ::number( keys, "bank", 0.0 );
		follower["accel"] = (float) ::number( keys, "ManualAccelSpeed", 0.0 ) * units;
		follower["decel"] = (float) ::number( keys, "ManualDecelSpeed", 0.0 ) * units;
		follower["units"] = units;
		ext::json::Value sounds = ext::json::object();
		::put( sounds, "move", ::sound( ::text( keys, "MoveSound" ) ) );
		::put( sounds, "start", ::sound( ::text( keys, "StartSound" ) ) );
		::put( sounds, "stop", ::sound( ::text( keys, "StopSound" ) ) );
		if ( !sounds.empty() ) follower["sounds"] = sounds;
		::listed( metadata, "PathFollowerBehavior" );
		if ( flags & 8 ) metadata["physics"]["type"] = "none";
		else ::moving( metadata, bounds );
	}
	// a brush that goes along its corners at its speed (0: Source's 100), from the first on by itself when it has no name (else when it is told), its
	// box's centre on them, unturned; flag 8 not solid
	else if ( classname == "func_train" ) {
		auto& follower = metadata["follower"];
		double speed = ::number( keys, "speed", 0.0 );
		if ( speed == 0.0 ) speed = 100.0;
		follower["mode"] = "corners";
		follower["first"] = ::text( keys, "target" );
		follower["max"] = (float) speed * units;
		follower["speed"] = ::text( keys, "targetname" ).empty() ? (float) speed * units : 0.0f;
		follower["facing"] = "none";
		if ( bounds ) follower["offset"] = uf::vector::encode( -impl::convertPos( ( bounds->min + bounds->max ) * 0.5f ) );
		follower["units"] = units;
		ext::json::Value sounds = ext::json::object();
		::put( sounds, "move", ::sound( ::text( keys, "noise1" ) ) );
		::put( sounds, "stop", ::sound( ::text( keys, "noise2" ) ) );
		if ( !sounds.empty() ) follower["sounds"] = sounds;
		::listed( metadata, "PathFollowerBehavior" );
		if ( flags & 8 ) metadata["physics"]["type"] = "none";
		else ::moving( metadata, bounds );
	}
	// a node of a path: its next (`target`) and alternate (`altpath`) as links, its speed; a track's flags 1 the end of the line, 4 its alternate the way
	// back, 8 a train that passes goes at the tracks' speeds, 16 teleported to, 0x8000 its alternate taken; orientationtype 2 its own angles; a corner's
	// wait (less than 0: until told), flags 1 waits until told, 2 teleported to
	else if ( classname == "path_track" || classname == "path_corner" ) {
		auto& node = metadata["pathNode"];
		node["speed"] = (float) std::abs( ::number( keys, "speed", 0.0 ) ) * units;
		auto& links = metadata["io"]["links"];
		if ( !links.is_array() ) links = ext::json::array();
		const auto link = [&]( const char* relation, const uf::stl::string& target ) {
			if ( target.empty() ) return;
			ext::json::Value made;
			made["relation"] = relation;
			made["target"] = target;
			links.emplace_back( made );
		};
		link( "next", ::text( keys, "target" ) );
		if ( classname == "path_track" ) {
			link( "alternate", ::text( keys, "altpath" ) );
			node["disabled"] = ( flags & 1 ) != 0;
			node["reverseBranch"] = ( flags & 4 ) != 0;
			node["stopControl"] = ( flags & 8 ) != 0;
			node["teleport"] = ( flags & 16 ) != 0;
			node["alternateTaken"] = ( flags & 0x8000 ) != 0;
			if ( (int) ::number( keys, "orientationtype", 1.0 ) == 2 ) { const auto pyr = ::triple( keys, "angles" ); node["facing"] = uf::vector::encode( ::forward( pyr.x, pyr.y ) ); }
		} else {
			node["wait"] = (float) ::number( keys, "wait", 0.0 );
			node["stop"] = ( flags & 1 ) != 0;
			node["teleport"] = ( flags & 2 ) != 0;
		}
		::listed( metadata, "PathNodeBehavior" );
	}
	// a brush of the trigger material and no other class: a Trigger, its outputs (what its flags say, else the player)
	else if ( touched ) ::triggered( metadata, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	const auto voiced = [&]( const char* table ) { return metadata.contains( table ) && metadata[table].contains( "sounds" ) && ::sounds( metadata[table]["sounds"] ); };
	if ( voiced( "mover" ) || voiced( "button" ) || voiced( "follower" ) ) ::listed( metadata, "AudioEmitterBehavior" );
	return true;
}

void ext::valve::describeEntity( pod::Graph& graph, int32_t index ) {
	if ( index < 0 || index >= (int32_t) graph.nodes.size() ) return;
	auto& node = graph.nodes[index];
	if ( !uf::graph::saidOf( graph, node ).contains( "valve" ) || !ext::json::isObject( uf::graph::saidOf( graph, node )["valve"] ) ) return;
	const ext::json::Value keys = uf::graph::saidOf( graph, node )["valve"]; // (a copy: its metadata is added to)
	auto& metadata = uf::graph::saidOf( graph, node );
	const auto classname = ::text( keys, "classname" );
	const int flags = (int) ::number( keys, "spawnflags", 0.0 );
	const bool sky = ::key( keys, "skyboxed" ).as<bool>( false ); // (it stands in the 3D sky's room: drawn by its camera)

	// its name (a number too), its outputs as links beside those its classes made (a path node's next), each once, and its ID its hammerid
	const auto& targetname = ::key( keys, "targetname" );
	if ( targetname.is_string() || targetname.is_number() ) metadata["io"]["name"] = targetname.is_number() ? FMT_FORMAT( "{}", targetname.get<double>() ) : targetname.get<uf::stl::string>();
	if ( const auto& connections = ::key( keys, "connections" ); ext::json::isArray( connections ) ) {
		auto& io = metadata["io"];
		auto links = io.contains( "links" ) ? uf::io::linksOf( io["links"] ) : uf::stl::vector<uf::io::Link>{};
		for ( auto& link : uf::io::linksOf( connections ) ) if ( std::find( links.begin(), links.end(), link ) == links.end() ) links.emplace_back( std::move( link ) );
		io["links"] = uf::io::jsonOf( links );
	}
	if ( const auto& hammerid = ::key( keys, "hammerid" ); !ext::json::isNull( hammerid ) ) metadata["io"]["id"] = hammerid;

	const auto model = ::text( keys, "model" );
	// a dynamic prop that plays a sequence (DefaultAnim): its model as a graph of its own, skinned, the sequence playing (of its body and skin)
	if ( classname.starts_with( "prop_dynamic" ) && !::text( keys, "DefaultAnim" ).empty() && model.ends_with( ".mdl" ) ) {
		const auto sequence = ::text( keys, "DefaultAnim" );
		::once( metadata["imports"], "ent://animated.json" );
		::once( metadata["assets"], "valve://" + model );
		auto& own = metadata["graph"];
		own["key"] = FMT_FORMAT( "{}_{}", node.name, index );
		own["animations"]["animation"] = sequence;
		own["valve"]["animations"] = ext::json::array();
		own["valve"]["animations"].emplace_back( sequence );
		own["valve"]["body"] = (int32_t) ::number( keys, "body", ::number( keys, "SetBodyGroup", 0.0 ) );
		own["valve"]["skin"] = (int32_t) ::number( keys, "skin", 0.0 );
	}
	// a prop's body: its collision model's (else a box) about its mass's centre, its model's mass; only prop_physics and func_physbox move (not one whose
	// motion is off, nor one in the sky); held when it moves, is light enough and its flags let it be (a door says it is not)
	else if ( ( classname.starts_with( "prop_" ) || classname == "func_physbox" ) && 0 <= node.mesh && node.mesh < (int32_t) graph.meshes.size() ) {
		const auto& meshName = graph.meshes[node.mesh];
		const bool motionDisabled = ( flags & 8 ) != 0, preventPickup = ( flags & 512 ) != 0;
		const auto found = graph.made.models.find( meshName );
		const float baseMass = found != graph.made.models.end() ? found->second.mass : 1.0f;
		float massScale = (float) ::number( keys, "massScale", 1.0 );
		if ( !( classname.starts_with( "prop_physics" ) || classname == "func_physbox" ) || motionDisabled || sky ) massScale = 0;
		const float mass = baseMass * massScale;
		auto& physics = metadata["physics"];
		physics["type"] = massScale ? "obb" : "mesh";
		physics["mass"] = mass;
		physics["category"] = massScale ? "dynamic" : "static";
		if ( !uf::graph::colliderOf( graph, meshName ).empty() ) {
			physics["type"] = "hull";
			if ( found != graph.made.models.end() && found->second.centered ) physics["center"] = physics["offset"] = uf::vector::encode( found->second.center );
		}
		if ( !metadata.contains( "holdable" ) ) metadata["holdable"] = mass > 0.0f && mass <= 35.0f && !preventPickup; // (one that does not move is not: its mass is none)
	}
	// a hostage: one of the game's four characters
	else if ( classname == "hostage_entity" ) {
		::once( metadata["imports"], "ent://hostage.json" );
		::once( metadata["assets"], FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + index % 4 ) );
	}
	// a ladder is a volume that is climbed (its medium, from its brush), with no body
	else if ( classname == "func_ladder" ) {}
	// every other func_ brush is solid as the world is (func_wall, func_breakable_surf, func_lod unless its Solid says not, ...), but for the volumes that
	// are passed through: zones, clips of what is not the player, and effects drawn in a volume
	else if ( classname.starts_with( "func_" ) && ext::json::isNull( metadata["physics"] ) ) {
		static const char* volumes[] = {
			"func_illusionary", "func_areaportal", "func_areaportalwindow", "func_occluder", "func_precipitation", "func_dustmotes",
			"func_dustcloud", "func_smokevolume", "func_clip_vphysics", "func_vehicleclip", "func_buyzone", "func_bomb_target",
			"func_hostage_rescue", "func_no_defuse", "func_water_analog", "func_respawnroom", "func_regenerate", "func_capturezone",
		};
		const bool volume = classname.starts_with( "func_nav_" ) || std::any_of( std::begin( volumes ), std::end( volumes ), [&]( const char* name ){ return classname == name; } )
			|| ( classname == "func_lod" && ::number( keys, "Solid", 0.0 ) != 0.0 );
		metadata["physics"]["type"] = "mesh";
		metadata["physics"]["category"] = volume ? "trigger" : "static";
	}

	if ( sky && node.mesh >= 0 ) metadata["sky"] = true;
	// the 3D sky's camera: the sky is seen from it, the world's place over its scale
	if ( classname == "sky_camera" ) {
		metadata["skyCamera"]["scale"] = (float) ::number( keys, "scale", 16.0 );
		::listed( metadata, "SkyCameraBehavior" );
	}
	// (an export from before its ambient cube was its node's own)
	if ( !metadata.contains( "ambient" ) && ext::json::isArray( ::key( keys, "ambient" ) ) ) metadata["ambient"] = ::key( keys, "ambient" );

	// a spot's cone (`_cone` degrees, all within `_inner_cone`, `_exponent` between: Hammer's 45, 30, 1), a sun (the map's first light_environment: its
	// `_light`'s colour and brightness, the rest dark; `SunSpreadAngle`), each facing as its angles say (a `pitch` is the angle turned over) unless it has
	// a parent
	if ( classname == "light_spot" || classname == "light_environment" ) {
		auto light = graph.lights.find( FMT_FORMAT( "{}_{}", node.name, index ) );
		if ( light == graph.lights.end() ) light = graph.lights.find( node.name );
		if ( light == graph.lights.end() ) return;
		auto& l = light->second;
		if ( classname == "light_spot" ) {
			const float outer = (float) ::number( keys, "_cone", 45.0 );
			const float inner = std::min( (float) ::number( keys, "_inner_cone", 30.0 ), outer );
			l.type = 2;
			l.cosOuter = std::cos( outer * RAD );
			l.cosInner = std::cos( inner * RAD );
			l.exponent = (float) ::number( keys, "_exponent", 1.0 );
		} else {
			int32_t first = -1;
			for ( size_t i = 0; first < 0 && i < graph.nodes.size(); ++i ) if ( graph.nodes[i].name == "light_environment" ) first = (int32_t) i;
			float said[4] = { 255.0f, 255.0f, 255.0f, 200.0f };
			const auto colour = ::text( keys, "_light" );
			const char* at = colour.c_str();
			for ( size_t i = 0; i < 4 && *at; ++i ) {
				char* end = nullptr;
				const float value = std::strtof( at, &end );
				if ( end == at ) break;
				said[i] = value;
				at = end;
			}
			l.type = 4;
			l.color = { std::pow( said[0] / 255.0f, 2.2f ), std::pow( said[1] / 255.0f, 2.2f ), std::pow( said[2] / 255.0f, 2.2f ) };
			l.intensity = index == first ? said[3] / 255.0f : 0.0f;
			l.spread = (float) ::number( keys, "SunSpreadAngle", 0.0 );
		}
		if ( !::text( keys, "parentname" ).empty() ) return;
		pod::Vector3f angles = ::triple( keys, "angles" );
		if ( ::has( keys, "pitch" ) ) angles.x = -(float) ::number( keys, "pitch", 0.0 );
		const float pitch = angles.x * RAD, yaw = angles.y * RAD;
		const pod::Vector3f source = { std::cos( pitch ) * std::cos( yaw ), std::cos( pitch ) * std::sin( yaw ), -std::sin( pitch ) };
		const pod::Vector3f direction = { -source.y, source.z, source.x };
		const pod::Vector3f forward = { 0, 0, 1 };
		const float cosine = uf::vector::dot( forward, direction );
		if ( cosine > 0.99999f ) node.transform.orientation = uf::quaternion::identity();
		else if ( cosine < -0.99999f ) node.transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 3.14159265358979f );
		else node.transform.orientation = uf::quaternion::axisAngle( uf::vector::normalize( uf::vector::cross( forward, direction ) ), std::acos( cosine ) );
	}
}
#endif
