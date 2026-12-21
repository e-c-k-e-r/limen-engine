// a Source entity's keys as the engine's classes, at import: what Source's server makes of them (doors.cpp, buttons.cpp, bmodels.cpp, props.cpp,
// func_movelinear.cpp, logicrelay.cpp, logicentities.cpp, logicauto.cpp, triggers.cpp, filters.cpp, trains.cpp, pathtrack.cpp, lights.cpp,
// dynamiclight.cpp, sound.cpp, func_break.cpp), in metres, degrees and seconds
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

const uf::stl::string* ext::valve::Entity::key( const uf::stl::string& name ) const {
	if ( auto found = keys.find( name ); found != keys.end() ) return &found->second;
	const auto lower = uf::string::lowercase( name );
	for ( const auto& [ k, v ] : keys ) if ( uf::string::lowercase( k ) == lower ) return &v;
	return NULL;
}
uf::stl::string ext::valve::Entity::text( const uf::stl::string& name, const uf::stl::string& fallback ) const {
	const auto* value = key( name );
	return value ? uf::string::trim( *value ) : fallback;
}
double ext::valve::Entity::number( const uf::stl::string& name, double fallback ) const {
	const auto* value = key( name );
	if ( !value ) return fallback;
	char* end = nullptr;
	const double read = std::strtod( value->c_str(), &end );
	return end != value->c_str() ? read : fallback;
}

namespace {
	using Entity = ext::valve::Entity;
	using Builder = uf::description::Builder;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	constexpr uint32_t PLAYERS = 1; // (a Trigger's `who`)

	// three numbers of a key ("p y r")
	pod::Vector3f triple( const Entity& keys, const char* name ) {
		pod::Vector3f out = {};
		const auto text = keys.text( name );
		const char* at = text.c_str();
		for ( size_t i = 0; i < 3 && *at; ++i ) {
			while ( *at == ' ' || *at == ',' || *at == '\t' ) ++at;
			char* end = nullptr;
			out[i] = std::strtof( at, &end );
			if ( end == at ) break;
			at = end;
		}
		return out;
	}
	// Source's AngleVectors forward (cp cy, cp sy, -sp), in the engine's axes
	pod::Vector3f forward( float pitch, float yaw ) {
		pitch *= RAD; yaw *= RAD;
		return uf::vector::normalize( pod::Vector3f{ -( std::sin( yaw ) * std::cos( pitch ) ), -std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ) } );
	}
	// a door's or button's way: movedir, else angle (-1 up, -2 down, else a yaw)
	pod::Vector3f wayOf( const Entity& keys ) {
		if ( !keys.text( "movedir" ).empty() ) { const auto pyr = ::triple( keys, "movedir" ); return ::forward( pyr.x, pyr.y ); }
		if ( keys.has( "angle" ) ) {
			const float angle = (float) keys.number( "angle", 0.0 );
			if ( angle == -1.0f ) return { 0, 1, 0 };
			if ( angle == -2.0f ) return { 0, -1, 0 };
			return ::forward( 0.0f, angle );
		}
		return ::forward( 0.0f, 0.0f );
	}
	// travel along its way: its size less 2 (Source's) less its lip, Source's units
	float travel( const pod::Vector3f& way, const pod::Vector3f& size, float lip ) {
		const pod::Vector3f s = { std::abs( size.y ) - 2.0f, std::abs( size.z ) - 2.0f, std::abs( size.x ) - 2.0f }; // (engine axes)
		return std::abs( way.x * s.x ) + std::abs( way.y * s.y ) + std::abs( way.z * s.z ) - lip;
	}
	// turning axis: Source's z, else x (roll) or y (pitch) by a flag
	pod::Vector3f axisOf( int flags, int x, int y ) {
		pod::Vector3f axis = { 0, 0, 1 };
		if ( flags & x ) axis = { 1, 0, 0 };
		else if ( flags & y ) axis = { 0, 1, 0 };
		return impl::convertPos( axis, 1.0f );
	}
	// a file under sound/, else a sound script
	uf::stl::string sound( const uf::stl::string& key ) {
		size_t at = 0;
		while ( at < key.size() && uf::stl::string( "*#@<>^)($?!~%&}" ).find( key[at] ) != uf::stl::string::npos ) ++at; // (Source's sound prefixes)
		const auto name = uf::string::trim( key.substr( at ) );
		if ( name.empty() ) return "";
		const auto lower = uf::string::lowercase( name );
		if ( lower.ends_with( ".wav" ) || lower.ends_with( ".mp3" ) || lower.ends_with( ".ogg" ) ) return "valve://sound/" + uf::string::replace( lower, "\\", "/" );
		return "script:" + name;
	}
	uf::stl::string buttonSound( int index ) { return index > 0 ? FMT_FORMAT( "script:Buttons.snd{}", index ) : uf::stl::string(); }
	// a sound set where there is one; true when set
	bool put( Builder& b, const char* name, const uf::stl::string& ref ) {
		if ( ref.empty() ) return false;
		b.set( name, ref );
		return true;
	}
	// box of its brush model, metres about its origin
	void boxed( Builder& b, const pod::AABB& bounds ) {
		const pod::Vector3f half = ( bounds.max - bounds.min ) * 0.5f;
		const pod::Vector3f extent = impl::convertPos( { std::max( half.x, 0.0f ), std::max( half.y, 0.0f ), std::max( half.z, 0.0f ) } );
		b.set( "physics.type", "bounding box" );
		b.set( "physics.center", impl::convertPos( ( bounds.min + bounds.max ) * 0.5f ) );
		b.set( "physics.extent", pod::Vector3f{ std::abs( extent.x ), std::abs( extent.y ), std::abs( extent.z ) } );
	}
	// moves: pushes what it meets, massless, a box of its brush model (none: of its mesh)
	void moving( Builder& b, Entity& keys, const pod::AABB* bounds ) {
		if ( keys.bodied ) return;
		keys.bodied = true;
		b.set( "physics.type", "bounding box" );
		b.set( "physics.mass", 0.0f );
		if ( bounds ) ::boxed( b, *bounds );
	}
	// a func_breakable's break sound by material (Source's Die)
	uf::stl::string breakSound( int material ) {
		static const char* const SOUNDS[] = { "Breakable.Glass", "Breakable.Crate", "Breakable.Metal", "Breakable.Flesh", "Breakable.Concrete", "Breakable.Ceiling", "Breakable.Computer", "", "Breakable.Concrete", "Breakable.Flesh", "" };
		return 0 <= material && material < (int) ( sizeof( SOUNDS ) / sizeof( *SOUNDS ) ) && *SOUNDS[material] ? uf::stl::string( "script:" ) + SOUNDS[material] : uf::stl::string();
	}
	// stays: its mesh, else (no faces: nodraw) a box of its brush model
	void standing( Builder& b, Entity& keys, const pod::Node& node, const pod::AABB* bounds, const char* category ) {
		if ( keys.bodied ) return;
		keys.bodied = true;
		if ( node.mesh < 0 && bounds ) ::boxed( b, *bounds );
		else b.set( "physics.type", "mesh" );
		b.set( "physics.category", category );
	}
	// what every func_door says: when it comes back, what opens it, its sounds (true: it has one)
	bool doorKeys( const Entity& keys, Builder& b, int flags ) {
		float wait = (float) keys.number( "wait", 4.0 );
		if ( flags & 32 ) wait = -1.0f; // (toggle: stays)
		b.set( "mover.wait", wait );
		b.set( "mover.use", ( flags & 256 ) != 0 );
		b.set( "mover.touch", ( flags & 1024 ) != 0 );
		b.set( "mover.npcs", ( flags & 512 ) == 0 );
		b.set( "mover.locked", ( flags & 2048 ) != 0 );
		b.set( "mover.blockDamage", (float) keys.number( "dmg", 0.0 ) );
		b.set( "mover.forceClosed", keys.number( "forceclosed", 0.0 ) != 0.0 );
		b.set( "mover.loopSound", keys.number( "loopmovesound", 0.0 ) != 0.0 );
		if ( flags & 4096 ) return false; // (silent)
		const auto moves = ::sound( keys.text( "noise1" ) ), stops = ::sound( keys.text( "noise2" ) );
		const auto closes = ::sound( keys.text( "startclosesound" ) ), shuts = ::sound( keys.text( "closesound" ) );
		bool voiced = false;
		voiced |= ::put( b, "mover.sounds.opening", moves );
		voiced |= ::put( b, "mover.sounds.open", stops );
		voiced |= ::put( b, "mover.sounds.closing", closes.empty() ? moves : closes );
		voiced |= ::put( b, "mover.sounds.closed", shuts.empty() ? stops : shuts );
		voiced |= ::put( b, "mover.sounds.locked", ::sound( keys.text( "locked_sound" ) ) );
		voiced |= ::put( b, "mover.sounds.unlocked", ::sound( keys.text( "unlocked_sound" ) ) );
		return voiced;
	}
	// func_button, func_rot_button (true: it has a sound)
	bool buttonKeys( const Entity& keys, Builder& b, int flags, bool used ) {
		float wait = (float) keys.number( "wait", 1.0 );
		if ( wait == 0.0f ) wait = 1.0f;
		b.set( "button.mode", ( flags & 32 ) ? "toggle" : "momentary" );
		b.set( "button.wait", wait );
		b.set( "button.use", used );
		b.set( "button.touch", ( flags & 256 ) != 0 );
		b.set( "button.damage", ( flags & 512 ) != 0 );
		b.set( "button.locked", ( flags & 2048 ) != 0 );
		bool voiced = false;
		voiced |= ::put( b, "button.sounds.press", ::buttonSound( (int) keys.number( "sounds", 0.0 ) ) );
		voiced |= ::put( b, "button.sounds.locked", ::buttonSound( (int) keys.number( "locked_sound", 0.0 ) ) );
		voiced |= ::put( b, "button.sounds.unlocked", ::buttonSound( (int) keys.number( "unlocked_sound", 0.0 ) ) );
		return voiced;
	}
	// what touches a trigger, from its flags (1 players, 2 npcs, 4 pushables and 8 physics: what has a body with mass, 64 all; none: `otherwise`)
	uint32_t whoOf( int flags, uint32_t otherwise ) {
		uint32_t who = (uint32_t) flags & ( 1 | 2 | 64 );
		if ( flags & ( 4 | 8 ) ) who |= 8;
		return who ? who : otherwise;
	}
	// a trigger brush: its body a box of its brush model (faces or not), passed through
	void triggered( Builder& b, Entity& keys, int flags, const pod::AABB* bounds, uint32_t who ) {
		b.set( "trigger.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.set( "trigger.who", who );
		const auto filter = keys.text( "filtername" );
		if ( !filter.empty() ) b.set( "trigger.filter", filter );
		b.behavior( "TriggerBehavior" );
		if ( keys.bodied ) return;
		keys.bodied = true;
		if ( bounds ) ::boxed( b, *bounds );
		else b.set( "physics.type", "bounding box" ); // (of its mesh)
		b.set( "physics.mass", 0.0f );
		b.set( "physics.category", "trigger" );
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

bool ext::valve::describeClass( uf::graph::ImportContext& graph, const pod::Node& node, Entity& keys, const pod::AABB* bounds, bool touched ) {
	if ( keys.keys.empty() ) return false;
	const auto classname = keys.text( "classname" );
	if ( !describesClass( classname ) && !touched ) return false;
	auto& b = uf::graph::builderOf( graph, node );
	const int flags = (int) keys.number( "spawnflags", 0.0 );
	const float units = impl::sourceToMeters;
	const pod::Vector3f extent = bounds ? bounds->max - bounds->min : pod::Vector3f{};
	const pod::Vector3f* size = bounds ? &extent : NULL;
	bool voiced = false; // (a mover's, button's or follower's sound: AudioEmitterBehavior)

	// a switched or patterned light (named, styled, patterned, or dark at first; the sun only when switched): its pattern a style's letters (1-12, as
	// its lightmaps; else `pattern`, else its default style's), its lightmap layer its style from 32 (a named light's). light_dynamic starts lit (its
	// flag 1 is not `Initially Dark`) and is in no lightmap
	if ( classname == "light" || classname == "light_spot" || classname == "light_dynamic" || classname == "light_environment" ) {
		const bool dynamic = classname == "light_dynamic";
		const int style = (int) keys.number( "style", 0.0 );
		const auto pattern = uf::string::lowercase( keys.text( "pattern" ) );
		const bool dark = !dynamic && ( flags & 1 );
		if ( classname == "light_environment" ? style < 32 : ( keys.text( "targetname" ).empty() && style == 0 && pattern.empty() && !dark ) ) return false;
		b.set( "lightControl.on", !dark );
		uf::stl::string letters = pattern;
		if ( letters.empty() ) letters = uf::lightmap::pattern( style >= 32 ? (int) keys.number( "defaultstyle", 0.0 ) : style );
		b.set( "lightControl.pattern", letters.empty() ? uf::stl::string( "m" ) : letters );
		if ( style >= 32 && !dynamic ) b.set( "lightControl.layer", (int32_t) style );
		b.behavior( "LightControlBehavior" );
		return true;
	}
	// a place's sound: as loud as `health` (0-10), as high as `pitch` (100 as it is), heard to its radius; flags 1 everywhere, 16 silent at first, 32
	// not looped (once each time told, never at the start: Source starts only what loops)
	if ( classname == "ambient_generic" ) {
		const bool once = ( flags & 32 ) != 0;
		b.set( "ambientSound.sound", ::sound( keys.text( "message" ) ) );
		b.set( "ambientSound.on", !( flags & 16 ) && !once );
		b.set( "ambientSound.loop", once ? "no" : "auto" );
		b.set( "ambientSound.spatial", ( flags & 1 ) == 0 );
		b.set( "ambientSound.volume", std::clamp( (float) keys.number( "health", 10.0 ) / 10.0f, 0.0f, 1.0f ) );
		b.set( "ambientSound.pitch", std::clamp( (float) keys.number( "pitch", 100.0 ), 1.0f, 255.0f ) / 100.0f );
		b.set( "ambientSound.radius", std::max( 0.0f, (float) keys.number( "radius", 1250.0 ) ) * units );
		b.set( "ambientSound.fade", pod::Vector2f{ std::clamp( (float) keys.number( "fadein", 0.0 ), 0.0f, 100.0f ), std::clamp( (float) keys.number( "fadeout", 0.0 ), 0.0f, 100.0f ) } );
		b.set( "ambientSound.volumeUnits", 0.1f );
		b.set( "ambientSound.pitchUnits", 0.01f );
		b.behavior( "AmbientSoundBehavior" );
		b.behavior( "AudioEmitterBehavior" );
		return true;
	}
	// what breaks: its health (none or 1: only by Break), hurt by impacts (not 0x400; 0x200 the first breaks it) scaled by physdamagescale, its
	// material's sound; a physics prop that says its health (its model's prop data not read), at Source's prop scale, silent
	if ( classname == "func_breakable" || classname.starts_with( "prop_physics" ) ) {
		const bool prop = classname != "func_breakable";
		const float health = std::max( 0.0f, (float) keys.number( "health", 0.0 ) );
		if ( prop && health <= 0.0f ) return false;
		const bool triggered = !prop && ( flags & 1 );
		b.set( "breakable.impact", !triggered && !( flags & 0x400 ) );
		b.set( "breakable.immediate", !prop && ( flags & 0x200 ) );
		const double scale = keys.number( "physdamagescale", prop ? 0.1 : 1.0 );
		b.set( "breakable.scale", (float) ( scale == 0.0 ? 1.0 : scale ) );
		::put( b, "breakable.sound", prop ? uf::stl::string() : ::breakSound( (int) keys.number( "material", 0.0 ) ) );
		b.set( "health.health", triggered ? 0.0f : health );
		b.behavior( "HealthBehavior" );
		b.behavior( "BreakableBehavior" );
		b.behavior( "AudioEmitterBehavior" );
		if ( !prop ) ::standing( b, keys, node, bounds, "static" );
		return true;
	}

	// slides between two places: func_door, func_movelinear, func_water_analog
	if ( classname == "func_door" || classname == "func_movelinear" || classname == "func_water_analog" ) {
		const auto way = ::wayOf( keys );
		b.set( "mover.mode", "slide" );
		b.set( "mover.direction", way );
		b.set( "mover.units", units );
		float distance = -1.0f; // (unknown: measured from its body)
		if ( classname == "func_door" ) {
			const float lip = (float) keys.number( "lip", 0.0 );
			b.set( "mover.lip", lip * units );
			if ( size ) distance = std::max( 0.0f, ::travel( way, *size, lip ) ) * units;
			b.set( "mover.speed", (float) ( keys.number( "speed", 100.0 ) == 0.0 ? 100.0 : keys.number( "speed", 100.0 ) ) * units );
			voiced |= ::doorKeys( keys, b, flags );
			// starts open: put there (its map has it shut)
			if ( ( keys.number( "spawnpos", 0.0 ) == 1.0 || ( flags & 1 ) ) && distance > 0.0f ) {
				b.position( b.description().transform.position + way * distance );
				b.set( "mover.position", 1.0f );
			}
		} else {
			// (where its map has it is `startposition` of the way)
			distance = (float) keys.number( "movedistance", 100.0 ) * units;
			b.set( "mover.speed", (float) keys.number( "speed", 100.0 ) * units );
			b.set( "mover.position", std::clamp( (float) keys.number( "startposition", 0.0 ), 0.0f, 1.0f ) );
			b.set( "mover.wait", -1.0f );
			b.set( "mover.use", false );
			b.set( "mover.blockDamage", (float) keys.number( "BlockDamage", 0.0 ) );
			const auto starts = ::sound( keys.text( "StartSound" ) ), stops = ::sound( keys.text( "StopSound" ) );
			voiced |= ::put( b, "mover.sounds.opening", starts );
			voiced |= ::put( b, "mover.sounds.closing", starts );
			voiced |= ::put( b, "mover.sounds.open", stops );
			voiced |= ::put( b, "mover.sounds.closed", stops );
		}
		if ( distance >= 0.0f ) b.set( "mover.distance", distance );
		b.behavior( "MoverBehavior" );
		if ( classname != "func_water_analog" ) ::moving( b, keys, bounds ); // (water is a volume)
	}
	// turns about its origin between two facings
	else if ( classname == "func_door_rotating" ) {
		const auto axis = ::axisOf( flags, 64, 128 );
		// (Source turns the other way about the engine's axis: its axes are mirrored)
		float angle = -(float) keys.number( "distance", 90.0 );
		if ( flags & 2 ) angle = -angle;
		b.set( "mover.mode", "rotate" );
		b.set( "mover.axis", axis );
		b.set( "mover.turnSpeed", (float) ( keys.number( "speed", 100.0 ) == 0.0 ? 100.0 : keys.number( "speed", 100.0 ) ) );
		b.set( "mover.swing", ( flags & 16 ) ? "fixed" : "away" );
		b.set( "mover.units", units );
		voiced |= ::doorKeys( keys, b, flags );
		// starts open: turned back to where its map has it (Source swaps its two facings)
		if ( flags & 1 ) {
			b.orientation( uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::axisAngle( axis, angle * RAD ), b.description().transform.orientation ) ) );
			angle = -angle;
		}
		b.set( "mover.angle", angle );
		b.behavior( "MoverBehavior" );
		::moving( b, keys, bounds );
	}
	// a model's door, hinged at its origin about its own up
	else if ( classname == "prop_door_rotating" ) {
		const auto axis = uf::vector::normalize( uf::quaternion::rotate( b.description().transform.orientation, pod::Vector3f{ 0, 1, 0 } ) );
		const float distance = (float) keys.number( "distance", 90.0 );
		const int opendir = (int) keys.number( "opendir", 0.0 );
		float angle = opendir == 2 ? distance : -distance;
		b.set( "mover.mode", "rotate" );
		b.set( "mover.axis", axis );
		b.set( "mover.turnSpeed", (float) keys.number( "speed", 100.0 ) );
		b.set( "mover.wait", (float) keys.number( "returndelay", -1.0 ) );
		b.set( "mover.swing", opendir == 0 ? "away" : "fixed" );
		b.set( "mover.use", ( flags & 32768 ) == 0 );
		b.set( "mover.locked", ( flags & 2048 ) != 0 );
		b.set( "mover.forceClosed", keys.number( "forceclosed", 0.0 ) != 0.0 );
		b.set( "mover.blockDamage", (float) keys.number( "dmg", 0.0 ) );
		b.set( "mover.units", units );
		// none set: the stock door's (its hardware's are its model's, not read)
		const auto soundOr = [&]( const char* name, const char* otherwise ) { const auto s = ::sound( keys.text( name ) ); return s.empty() ? uf::stl::string( otherwise ) : s; };
		voiced |= ::put( b, "mover.sounds.opening", soundOr( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		voiced |= ::put( b, "mover.sounds.closing", soundOr( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		voiced |= ::put( b, "mover.sounds.open", soundOr( "soundopenoverride", "" ) );
		voiced |= ::put( b, "mover.sounds.closed", soundOr( "soundcloseoverride", "valve://sound/doors/default_stop.wav" ) );
		voiced |= ::put( b, "mover.sounds.locked", soundOr( "soundlockedoverride", "valve://sound/doors/default_locked.wav" ) );
		voiced |= ::put( b, "mover.sounds.unlocked", soundOr( "soundunlockedoverride", "" ) );
		// starts open (forward, back): put there
		const int spawnpos = (int) keys.number( "spawnpos", 0.0 );
		if ( spawnpos == 1 || spawnpos == 2 ) {
			if ( spawnpos == 2 ) angle = -angle;
			b.orientation( uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::axisAngle( axis, angle * RAD ), b.description().transform.orientation ) ) );
			b.set( "mover.position", 1.0f );
		}
		b.set( "mover.angle", angle );
		b.behavior( "MoverBehavior" ); // (its body is a prop's: its model's)
		b.set( "holdable", false );
		keys.holdable = true;
	}
	// a pressed brush, sliding or turning (none: Don't move)
	else if ( classname == "func_button" || classname == "func_rot_button" ) {
		const bool rotating = classname == "func_rot_button";
		voiced |= ::buttonKeys( keys, b, flags, rotating || ( flags & 1024 ) != 0 ); // (a func_button is used only with its flag; a lever always)
		double speed = keys.number( "speed", 40.0 );
		if ( speed == 0.0 ) speed = 40.0;
		bool moves = rotating || !( flags & 1 );
		float distance = -1.0f;
		pod::Vector3f way = {};
		double lip = 0.0;
		if ( !rotating && moves ) {
			way = ::wayOf( keys );
			lip = keys.number( "lip", 0.0 );
			if ( lip == 0.0 ) lip = 4.0;
			if ( size ) {
				distance = ::travel( way, *size, (float) lip );
				if ( distance < 1.0f ) moves = false; // (less than a unit: still)
			}
		}
		if ( moves ) {
			b.set( "mover.wait", -1.0f ); // (its button brings it back)
			b.set( "mover.use", false );
			b.set( "mover.npcs", false );
			b.set( "mover.units", units );
			if ( rotating ) {
				float angle = -(float) keys.number( "distance", 90.0 );
				if ( flags & 2 ) angle = -angle;
				b.set( "mover.mode", "rotate" );
				b.set( "mover.axis", ::axisOf( flags, 64, 128 ) );
				b.set( "mover.angle", angle );
				b.set( "mover.turnSpeed", (float) speed );
			} else {
				b.set( "mover.mode", "slide" );
				b.set( "mover.direction", way );
				b.set( "mover.lip", (float) lip * units );
				b.set( "mover.speed", (float) speed * units );
				if ( distance >= 0.0f ) b.set( "mover.distance", distance * units );
			}
			b.behavior( "MoverBehavior" );
		}
		b.behavior( "ButtonBehavior" );
		::moving( b, keys, bounds );
	}
	// spins
	else if ( classname == "func_rotating" ) {
		b.set( "rotator.axis", ::axisOf( flags, 4, 8 ) );
		b.set( "rotator.speed", (float) keys.number( "maxspeed", 100.0 ) );
		b.set( "rotator.on", ( flags & 1 ) != 0 );
		b.set( "rotator.reverse", ( flags & 2 ) != 0 );
		// (to full speed: a fifth of it a tenth of a second times its friction, with Acc/Dcc)
		double friction = keys.number( "fanfriction", 20.0 ) / 100.0;
		if ( friction <= 0.0 ) friction = 1.0;
		b.set( "rotator.spinUp", ( flags & 16 ) ? (float) ( 0.5 / friction ) : 0.0f );
		b.set( "rotator.blockDamage", (float) keys.number( "dmg", 0.0 ) );
		const bool sounded = ::put( b, "rotator.sound", ::sound( keys.text( "message" ) ) );
		b.behavior( "RotatorBehavior" );
		if ( sounded ) b.behavior( "AudioEmitterBehavior" );
		::standing( b, keys, node, bounds, ( flags & 64 ) ? "trigger" : "static" ); // (64: not solid)
	}
	// turned off and on
	else if ( classname == "func_brush" || classname == "func_wall_toggle" ) {
		if ( classname == "func_brush" ) {
			b.set( "brush.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
			const int solidity = (int) keys.number( "Solidity", 0.0 );
			b.set( "brush.solidity", solidity == 1 ? "never" : solidity == 2 ? "always" : "normal" );
		} else b.set( "brush.enabled", ( flags & 1 ) == 0 );
		b.behavior( "BrushBehavior" );
		::standing( b, keys, node, bounds, "static" );
	}
	// passes on what it is told: once (1: Source removes it), again at once (2: else after its last output)
	else if ( classname == "logic_relay" ) {
		b.set( "relay.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.set( "relay.once", ( flags & 1 ) != 0 );
		b.set( "relay.refire", ( flags & 2 ) ? "fast" : "wait" );
		b.behavior( "RelayBehavior" );
	}
	// OnTimer every RefireTime (0.01 the least), or a pick between its bounds; 1: High and Low by turns
	else if ( classname == "logic_timer" ) {
		b.set( "timer.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.set( "timer.interval", std::max( 0.01f, (float) keys.number( "RefireTime", 0.0 ) ) );
		if ( keys.number( "UseRandomTime", 0.0 ) != 0.0 ) b.set( "timer.random", pod::Vector2f{ (float) keys.number( "LowerRandomBound", 0.0 ), (float) keys.number( "UpperRandomBound", 0.0 ) } );
		b.set( "timer.oscillate", ( flags & 1 ) != 0 );
		b.behavior( "TimerBehavior" );
	}
	// a number between its bounds (Source's a whole number)
	else if ( classname == "math_counter" ) {
		b.set( "counter.value", (float) (int) keys.number( "startvalue", 0.0 ) );
		b.set( "counter.min", (float) keys.number( "min", 0.0 ) );
		b.set( "counter.max", (float) keys.number( "max", 0.0 ) );
		b.set( "counter.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.behavior( "CounterBehavior" );
	}
	// Case01 to Case16, to the last it says (one it does not say is none)
	else if ( classname == "logic_case" ) {
		uf::stl::vector<uf::stl::string> cases;
		for ( int i = 1; i <= 16; ++i ) {
			const auto value = keys.text( FMT_FORMAT( "Case{:02}", i ) );
			if ( value.empty() ) continue;
			cases.resize( i );
			cases[i - 1] = value;
		}
		b.set( "case.cases", cases );
		b.behavior( "CaseBehavior" );
	}
	// the map's start: 1, gone once it fired
	else if ( classname == "logic_auto" ) {
		b.set( "auto.remove", ( flags & 1 ) != 0 );
		const auto global = keys.text( "globalstate" );
		if ( !global.empty() ) b.set( "auto.globalState", global );
		b.behavior( "AutoBehavior" );
	}
	// touched more than once, after a wait (0: Source's 0.2; less than 0: once)
	else if ( classname == "trigger_multiple" || classname == "trigger_once" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		const float wait = (float) keys.number( "wait", 0.0 );
		if ( classname == "trigger_once" || wait < 0.0f ) b.set( "trigger.once", true );
		else b.set( "trigger.wait", wait == 0.0f ? 0.2f : wait );
	}
	// damage to what is in it (a second's worth a second, by halves), its kind and cap
	else if ( classname == "trigger_hurt" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "hurt.damage", (float) keys.number( "damage", 10.0 ) );
		b.set( "hurt.cap", (float) keys.number( "damagecap", 20.0 ) );
		b.set( "hurt.kind", (uint32_t) keys.number( "damagetype", 0.0 ) );
		b.behavior( "HurtBehavior" );
	}
	// what is in it goes its way (pushdir, world angles: made its own space's) at its speed (0: Source's 100)
	else if ( classname == "trigger_push" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		const auto pyr = ::triple( keys, "pushdir" );
		b.set( "push.direction", uf::quaternion::rotate( uf::quaternion::inverse( b.description().transform.orientation ), ::forward( pyr.x, pyr.y ) ) );
		const double speed = keys.number( "speed", 100.0 );
		b.set( "push.speed", (float) ( speed == 0.0 ? 100.0 : speed ) * units );
		b.behavior( "PushBehavior" );
	}
	// moved to its target (kept where it was from its landmark; 32: its facing kept)
	else if ( classname == "trigger_teleport" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "teleport.destination", keys.text( "target" ) );
		const auto landmark = keys.text( "landmark" );
		if ( !landmark.empty() ) b.set( "teleport.landmark", landmark );
		b.set( "teleport.orient", ( flags & 32 ) == 0 );
		b.behavior( "TeleportBehavior" );
	}
	// taken out (what its flags and filter let in; never the player)
	else if ( classname == "trigger_remove" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "remove.dynamic", false );
		b.behavior( "RemoveBehavior" );
	}
	// the player who comes in falls by the world's gravity times its own, and keeps it as it leaves
	else if ( classname == "trigger_gravity" ) {
		::triggered( b, keys, flags, bounds, ::PLAYERS );
		b.set( "gravity.scale", (float) keys.number( "gravity", 1.0 ) );
		b.set( "gravity.keep", true );
		b.behavior( "GravityBehavior" );
	}
	// any other trigger: its outputs (the player's where its flags say none: Source's own touch)
	else if ( classname.starts_with( "trigger_" ) ) ::triggered( b, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	// lets in by name, by class, by other filters (any: FilterType 1); Negated a number (Hammer's words are 0)
	else if ( classname == "filter_activator_name" || classname == "filter_activator_class" || classname == "filter_multi" ) {
		uf::stl::vector<uf::stl::string> list;
		const auto add = [&]( const char* key ) { const auto v = keys.text( key ); if ( !v.empty() ) list.emplace_back( v ); };
		if ( classname == "filter_activator_name" ) { add( "filtername" ); if ( !list.empty() ) b.set( "filter.names", list ); }
		else if ( classname == "filter_activator_class" ) { add( "filterclass" ); if ( !list.empty() ) b.set( "filter.classes", list ); }
		else {
			for ( int i = 1; i <= 5; ++i ) add( FMT_FORMAT( "Filter{:02}", i ).c_str() );
			if ( !list.empty() ) b.set( "filter.members", list );
			b.set( "filter.any", keys.number( "FilterType", 0.0 ) == 1.0 );
		}
		b.set( "filter.negate", keys.number( "Negated", 0.0 ) != 0.0 );
		b.behavior( "FilterBehavior" );
	}
	// a train on its track: `speed` its start, `startspeed` its most (else its speed, else 100), origin `height` over the track, facing a point
	// `wheels` on (orientationtype 0 never after it is put on, 2 and 3 its tracks' ways blended, 3 eased), its tracks' speeds blended (velocitytype);
	// flags 1 no pitch, 2 not driven (its tracks' speeds), 8 not solid, 16 never turned
	else if ( classname == "func_tracktrain" ) {
		const double speed = keys.number( "speed", 0.0 );
		double most = keys.number( "startspeed", 0.0 );
		if ( most == 0.0 ) most = speed != 0.0 ? std::abs( speed ) : 100.0;
		double wheels = keys.number( "wheels", 0.0 );
		if ( wheels <= 0.0 ) wheels = 100.0;
		const int orientation = (int) keys.number( "orientationtype", 1.0 ), velocity = (int) keys.number( "velocitytype", 0.0 );
		b.set( "follower.mode", "track" );
		b.set( "follower.first", keys.text( "target" ) );
		b.set( "follower.speed", (float) speed * units );
		b.set( "follower.max", (float) most * units );
		b.set( "follower.offset", pod::Vector3f{ 0, (float) keys.number( "height", 0.0 ) * units, 0 } );
		b.set( "follower.wheels", (float) wheels * units );
		b.set( "follower.facing", orientation == 0 ? "none" : orientation == 2 ? "blend" : orientation == 3 ? "eased" : "ahead" );
		b.set( "follower.blend", velocity == 1 ? "linear" : velocity == 2 ? "eased" : "none" );
		b.set( "follower.pitch", ( flags & 1 ) == 0 );
		b.set( "follower.driven", ( flags & 2 ) == 0 );
		b.set( "follower.fixed", ( flags & 16 ) != 0 );
		b.set( "follower.bank", (float) keys.number( "bank", 0.0 ) );
		b.set( "follower.accel", (float) keys.number( "ManualAccelSpeed", 0.0 ) * units );
		b.set( "follower.decel", (float) keys.number( "ManualDecelSpeed", 0.0 ) * units );
		b.set( "follower.units", units );
		voiced |= ::put( b, "follower.sounds.move", ::sound( keys.text( "MoveSound" ) ) );
		voiced |= ::put( b, "follower.sounds.start", ::sound( keys.text( "StartSound" ) ) );
		voiced |= ::put( b, "follower.sounds.stop", ::sound( keys.text( "StopSound" ) ) );
		b.behavior( "PathFollowerBehavior" );
		if ( flags & 8 ) { b.set( "physics.type", "none" ); keys.bodied = true; }
		else ::moving( b, keys, bounds );
	}
	// goes along its corners at its speed (0: Source's 100), from the first by itself when it has no name (else when told), its box's centre on
	// them, unturned; flag 8 not solid
	else if ( classname == "func_train" ) {
		double speed = keys.number( "speed", 0.0 );
		if ( speed == 0.0 ) speed = 100.0;
		b.set( "follower.mode", "corners" );
		b.set( "follower.first", keys.text( "target" ) );
		b.set( "follower.max", (float) speed * units );
		b.set( "follower.speed", keys.text( "targetname" ).empty() ? (float) speed * units : 0.0f );
		b.set( "follower.facing", "none" );
		if ( bounds ) b.set( "follower.offset", -impl::convertPos( ( bounds->min + bounds->max ) * 0.5f ) );
		b.set( "follower.units", units );
		voiced |= ::put( b, "follower.sounds.move", ::sound( keys.text( "noise1" ) ) );
		voiced |= ::put( b, "follower.sounds.stop", ::sound( keys.text( "noise2" ) ) );
		b.behavior( "PathFollowerBehavior" );
		if ( flags & 8 ) { b.set( "physics.type", "none" ); keys.bodied = true; }
		else ::moving( b, keys, bounds );
	}
	// a path's node: next (`target`) and alternate (`altpath`) as links, its speed; a track's flags 1 end of the line, 4 its alternate the way back,
	// 8 a train that passes takes the tracks' speeds, 16 teleported to, 0x8000 its alternate taken; orientationtype 2 its own angles; a corner's wait
	// (less than 0: until told), flags 1 waits until told, 2 teleported to
	else if ( classname == "path_track" || classname == "path_corner" ) {
		b.set( "pathNode.speed", (float) std::abs( keys.number( "speed", 0.0 ) ) * units );
		const auto link = [&]( const char* relation, const uf::stl::string& target ) {
			if ( target.empty() ) return;
			uf::io::Link made;
			made.relation = relation;
			made.target = target;
			if ( std::find( keys.links.begin(), keys.links.end(), made ) == keys.links.end() ) keys.links.emplace_back( std::move( made ) );
		};
		link( "next", keys.text( "target" ) );
		if ( classname == "path_track" ) {
			link( "alternate", keys.text( "altpath" ) );
			b.set( "pathNode.disabled", ( flags & 1 ) != 0 );
			b.set( "pathNode.reverseBranch", ( flags & 4 ) != 0 );
			b.set( "pathNode.stopControl", ( flags & 8 ) != 0 );
			b.set( "pathNode.teleport", ( flags & 16 ) != 0 );
			b.set( "pathNode.alternateTaken", ( flags & 0x8000 ) != 0 );
			if ( (int) keys.number( "orientationtype", 1.0 ) == 2 ) { const auto pyr = ::triple( keys, "angles" ); b.set( "pathNode.facing", ::forward( pyr.x, pyr.y ) ); }
		} else {
			b.set( "pathNode.wait", (float) keys.number( "wait", 0.0 ) );
			b.set( "pathNode.stop", ( flags & 1 ) != 0 );
			b.set( "pathNode.teleport", ( flags & 2 ) != 0 );
		}
		b.set( "io.links", keys.links );
		b.behavior( "PathNodeBehavior" );
	}
	// of the trigger material and no other class: a Trigger, its outputs (as its flags say, else the player)
	else if ( touched ) ::triggered( b, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	if ( voiced ) b.behavior( "AudioEmitterBehavior" );
	return true;
}

void ext::valve::describeEntity( uf::graph::ImportContext& graph, int32_t index, Entity& keys ) {
	const auto& nodes = graph.model->nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() || keys.keys.empty() ) return;
	const auto& node = nodes[index];
	auto& b = uf::graph::builderOf( graph, node );
	const auto classname = keys.text( "classname" );
	const int flags = (int) keys.number( "spawnflags", 0.0 );
	const bool sky = keys.skyboxed; // (drawn by the 3D sky's camera)

	// its name (a number too), its links: its classes' (a path node's next), then its outputs, each once; its ID its hammerid
	if ( const auto* name = keys.key( "targetname" ) ) b.set( "io.name", *name );
	if ( !keys.outputs.empty() ) {
		for ( const auto& link : keys.outputs ) if ( std::find( keys.links.begin(), keys.links.end(), link ) == keys.links.end() ) keys.links.emplace_back( link );
		b.set( "io.links", keys.links );
	}
	if ( keys.has( "hammerid" ) ) b.id( uf::description::Id::of( keys.text( "hammerid" ) ) );

	// a file it is made of and its model, once
	const auto made = [&]( const char* prefab, const uf::stl::string& asset ) {
		const auto& assets = b.description().assets;
		if ( std::any_of( assets.begin(), assets.end(), [&]( const auto& a ) { return a.uri == asset; } ) ) return;
		b.prefab( prefab );
		b.asset( asset );
	};
	const auto model = keys.text( "model" );
	// a dynamic prop that plays a sequence (DefaultAnim): its model a graph of its own, skinned, the sequence playing (of its body and skin)
	if ( classname.starts_with( "prop_dynamic" ) && !keys.text( "DefaultAnim" ).empty() && model.ends_with( ".mdl" ) ) {
		const auto sequence = keys.text( "DefaultAnim" );
		made( "ent://animated.json", "valve://" + model );
		b.set( "graph.key", FMT_FORMAT( "{}_{}", b.description().name, index ) );
		b.set( "graph.animations.animation", sequence );
		b.set( "graph.valve.sequences", uf::stl::vector<uf::stl::string>{ sequence } );
		b.set( "graph.valve.body", (int32_t) keys.number( "body", keys.number( "SetBodyGroup", 0.0 ) ) );
		b.set( "graph.valve.skin", (int32_t) keys.number( "skin", 0.0 ) );
	}
	// a prop's body: its collision model's (else a box) about its mass's centre, its model's mass; only prop_physics and func_physbox move (not with
	// motion off, nor in the sky); held when it moves, is light enough and its flags let it (a door says it is not)
	else if ( ( classname.starts_with( "prop_" ) || classname == "func_physbox" ) && 0 <= node.mesh && node.mesh < (int32_t) graph.model->meshes.size() ) {
		const auto& meshName = graph.model->meshes[node.mesh];
		const bool motionDisabled = ( flags & 8 ) != 0, preventPickup = ( flags & 512 ) != 0;
		const auto& model = keys.model;
		const float baseMass = model.read ? model.mass : 1.0f;
		float massScale = (float) keys.number( "massScale", 1.0 );
		if ( !( classname.starts_with( "prop_physics" ) || classname == "func_physbox" ) || motionDisabled || sky ) massScale = 0;
		const float mass = baseMass * massScale;
		b.set( "physics.type", massScale ? "obb" : "mesh" );
		b.set( "physics.mass", mass );
		b.set( "physics.category", massScale ? "dynamic" : "static" );
		if ( !uf::graph::colliderOf( *graph.model, meshName ).empty() ) {
			b.set( "physics.type", "hull" );
			if ( model.centered ) { b.set( "physics.center", model.center ); b.set( "physics.offset", model.center ); }
		}
		keys.bodied = true;
		if ( !keys.holdable ) { b.set( "holdable", mass > 0.0f && mass <= 35.0f && !preventPickup ); keys.holdable = true; } // (still: none, its mass is none)
	}
	// one of the game's four characters
	else if ( classname == "hostage_entity" ) made( "ent://hostage.json", FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + index % 4 ) );
	// a ladder: a volume that is climbed (its medium, from its brush), no body
	else if ( classname == "func_ladder" ) {}
	// every other func_ brush is solid as the world is (func_wall, func_breakable_surf, func_lod unless its Solid says not, ...), but the volumes
	// passed through: zones, clips of what is not the player, effects drawn in a volume
	else if ( classname.starts_with( "func_" ) && !keys.bodied ) {
		static const char* volumes[] = {
			"func_illusionary", "func_areaportal", "func_areaportalwindow", "func_occluder", "func_precipitation", "func_dustmotes",
			"func_dustcloud", "func_smokevolume", "func_clip_vphysics", "func_vehicleclip", "func_buyzone", "func_bomb_target",
			"func_hostage_rescue", "func_no_defuse", "func_water_analog", "func_respawnroom", "func_regenerate", "func_capturezone",
		};
		const bool volume = classname.starts_with( "func_nav_" ) || std::any_of( std::begin( volumes ), std::end( volumes ), [&]( const char* name ){ return classname == name; } )
			|| ( classname == "func_lod" && keys.number( "Solid", 0.0 ) != 0.0 );
		b.set( "physics.type", "mesh" );
		b.set( "physics.category", volume ? "trigger" : "static" );
		keys.bodied = true;
	}

	if ( sky && node.mesh >= 0 ) b.set( "sky", true );
	// the 3D sky's camera: the sky seen from it, the world's place over its scale
	if ( classname == "sky_camera" ) {
		b.set( "skyCamera.scale", (float) keys.number( "scale", 16.0 ) );
		b.behavior( "SkyCameraBehavior" );
	}

	// a spot's cone (`_cone` degrees, all within `_inner_cone`, `_exponent` between: Hammer's 45, 30, 1), a sun (the map's first light_environment:
	// its `_light`'s colour and brightness, the rest dark; SunSpreadAngle), each facing as its angles say (`pitch` turned over) unless parented
	if ( classname == "light_spot" || classname == "light_environment" ) {
		if ( classname == "light_spot" ) {
			const auto degrees = []( float angle ) { return std::round( angle * 1000.0f ) / 1000.0f; };
			const float outer = degrees( (float) keys.number( "_cone", 45.0 ) );
			const float inner = std::min( degrees( (float) keys.number( "_inner_cone", 30.0 ) ), outer );
			b.set( "light.type", (int32_t) 2 );
			b.set( "light.cone.outer", outer );
			b.set( "light.cone.inner", inner );
			b.set( "light.cone.exponent", (float) keys.number( "_exponent", 1.0 ) );
		} else {
			int32_t first = -1;
			for ( size_t i = 0; first < 0 && i < nodes.size(); ++i ) if ( uf::graph::nameOf( graph, (int32_t) i ) == "light_environment" ) first = (int32_t) i;
			float rgba[4] = { 255.0f, 255.0f, 255.0f, 200.0f };
			const auto colour = keys.text( "_light" );
			const char* at = colour.c_str();
			for ( size_t i = 0; i < 4 && *at; ++i ) {
				char* end = nullptr;
				const float value = std::strtof( at, &end );
				if ( end == at ) break;
				rgba[i] = value;
				at = end;
			}
			b.set( "light.type", (int32_t) 4 );
			b.set( "light.color", pod::Vector3f{ std::pow( rgba[0] / 255.0f, 2.2f ), std::pow( rgba[1] / 255.0f, 2.2f ), std::pow( rgba[2] / 255.0f, 2.2f ) } );
			b.set( "light.power", index == first ? rgba[3] / 255.0f : 0.0f );
			b.set( "light.spread", (float) keys.number( "SunSpreadAngle", 0.0 ) );
		}
		if ( !keys.text( "parentname" ).empty() ) return;
		pod::Vector3f angles = ::triple( keys, "angles" );
		if ( keys.has( "pitch" ) ) angles.x = -(float) keys.number( "pitch", 0.0 );
		const float pitch = angles.x * RAD, yaw = angles.y * RAD;
		const pod::Vector3f source = { std::cos( pitch ) * std::cos( yaw ), std::cos( pitch ) * std::sin( yaw ), -std::sin( pitch ) };
		const pod::Vector3f direction = { -source.y, source.z, source.x };
		const pod::Vector3f forward = { 0, 0, 1 };
		const float cosine = uf::vector::dot( forward, direction );
		if ( cosine > 0.99999f ) b.orientation( uf::quaternion::identity() );
		else if ( cosine < -0.99999f ) b.orientation( uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 3.14159265358979f ) );
		else b.orientation( uf::quaternion::axisAngle( uf::vector::normalize( uf::vector::cross( forward, direction ) ), std::acos( cosine ) ) );
	}
}
#endif
