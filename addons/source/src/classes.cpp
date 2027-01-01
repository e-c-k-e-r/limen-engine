// source entity keys as the engine's classes at import, following the server's doors.cpp, buttons.cpp, bmodels.cpp, props.cpp,
// func_movelinear.cpp, logicrelay.cpp, logicentities.cpp, logicauto.cpp, triggers.cpp, filters.cpp, trains.cpp, pathtrack.cpp, lights.cpp,
// dynamiclight.cpp, sound.cpp, func_break.cpp; metres, degrees, seconds
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/classes.h>
#include <limen/ext/valve/npcs.h>
#include <limen/ext/valve/soundscapes.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/items.h>
#include <limen/ext/valve/portal.h>
#include <limen/engine/npc/behavior.h>
#include <limen/engine/timeline/timeline.h>
#include <limen/engine/io/io.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/light/behavior.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/animation/animated.h>

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <cstdlib>
#include <functional>

const limen::stl::string* ext::valve::Entity::key( const limen::stl::string& name ) const {
	if ( auto found = keys.find( name ); found != keys.end() ) return &found->second;
	const auto lower = limen::string::lowercase( name );
	for ( const auto& [ k, v ] : keys ) if ( limen::string::lowercase( k ) == lower ) return &v;
	return NULL;
}
limen::stl::string ext::valve::Entity::text( const limen::stl::string& name, const limen::stl::string& fallback ) const {
	const auto* value = key( name );
	return value ? limen::string::trim( *value ) : fallback;
}
double ext::valve::Entity::number( const limen::stl::string& name, double fallback ) const {
	const auto* value = key( name );
	if ( !value ) return fallback;
	char* end = nullptr;
	const double read = std::strtod( value->c_str(), &end );
	return end != value->c_str() ? read : fallback;
}

limen::stl::vector<limen::stl::string> ext::valve::Entity::parametersOf( const limen::stl::string& input ) const {
	const auto wanted = limen::string::lowercase( input );
	limen::stl::vector<limen::stl::string> out;
	for ( const auto& [ name, parameter ] : inputs ) if ( name == wanted && std::find( out.begin(), out.end(), parameter ) == out.end() ) out.emplace_back( parameter );
	return out;
}
void ext::valve::gatherInputs( limen::stl::vector<Entity>& entities ) {
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<size_t>> named;
	for ( size_t i = 0; i < entities.size(); ++i ) {
		entities[i].inputs.clear();
		if ( const auto name = limen::string::lowercase( entities[i].text( "targetname" ) ); !name.empty() ) named[name].emplace_back( i );
	}
	for ( const auto& entity : entities ) for ( const auto& link : entity.outputs ) {
		const auto target = limen::string::lowercase( limen::string::trim( link.target ) );
		if ( target.empty() || target[0] == '!' ) continue;
		const auto input = limen::string::lowercase( link.input );
		if ( target.back() == '*' ) {
			const auto start = target.substr( 0, target.size() - 1 );
			for ( const auto& [ name, indices ] : named ) if ( name.starts_with( start ) ) for ( const auto i : indices ) entities[i].inputs.emplace_back( input, link.parameter );
		} else if ( const auto found = named.find( target ); found != named.end() ) for ( const auto i : found->second ) entities[i].inputs.emplace_back( input, link.parameter );
	}
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<size_t>> classes;
	for ( size_t i = 0; i < entities.size(); ++i ) { entities[i].scripted.clear(); entities[i].path.clear(); entities[i].actorModel.clear(); classes[limen::string::lowercase( entities[i].text( "classname" ) )].emplace_back( i ); }
	for ( auto& entity : entities ) {
		entity.parentModel.clear();
		auto parent = limen::string::lowercase( entity.text( "parentname" ) );
		parent = parent.substr( 0, parent.find( ',' ) ); // (its attachment after a comma)
		if ( const auto found = named.find( parent ); !parent.empty() && found != named.end() ) entity.parentModel = entities[found->second.front()].text( "model" );
	}
	// what act busy hints have NPCs play (their actbusy.txt entries' sequences)
	limen::stl::vector<limen::stl::string> busy;
	for ( const auto& entity : entities ) if ( limen::string::lowercase( entity.text( "classname" ) ) == "info_node_hint" ) if ( const auto* a = ext::valve::actBusyOf( entity.text( "hintactivity" ) ) )
		for ( const auto* name : { &a->entry, &a->busy, &a->exit } ) if ( !name->empty() && std::find( busy.begin(), busy.end(), *name ) == busy.end() ) busy.emplace_back( *name );
	for ( auto& entity : entities ) {
		const auto classname = limen::string::lowercase( entity.text( "classname" ) );
		// what an act busy goal's NPCs may play (by name, else by class)
		if ( ( classname == "ai_goal_actbusy" || classname == "ai_goal_actbusy_queue" ) && !busy.empty() ) {
			const auto who = limen::string::lowercase( entity.text( "actor" ) );
			limen::stl::vector<size_t> to;
			if ( who.ends_with( '*' ) ) { for ( const auto& [ name, indices ] : named ) if ( name.starts_with( who.substr( 0, who.size() - 1 ) ) ) to.insert( to.end(), indices.begin(), indices.end() ); } // (a name's start)
			else if ( named.count( who ) ) to = named.at( who );
			else if ( classes.count( who ) ) to = classes.at( who );
			for ( const auto i : to ) for ( const auto& name : busy ) if ( std::find( entities[i].scripted.begin(), entities[i].scripted.end(), name ) == entities[i].scripted.end() ) entities[i].scripted.emplace_back( name );
		}
		// what a choreographed scene's actors play (its parts' clips: sequences, gestures) on the NPCs they are (by name, a !targetN its keys', else
		// by class)
		if ( classname == "logic_choreographed_scene" && !entity.text( "SceneFile" ).empty() ) {
			limen::timeline::Timeline timeline;
			if ( limen::timeline::load( entity.text( "SceneFile" ), timeline ) ) for ( const auto& event : timeline.events ) {
				if ( event.kind != limen::timeline::Event::PLAY || event.actor.empty() ) continue;
				auto who = limen::string::lowercase( event.actor );
				if ( who.starts_with( "!target" ) ) who = limen::string::lowercase( entity.text( "target" + who.substr( 7 ) ) );
				const auto* to = named.count( who ) ? &named.at( who ) : classes.count( who ) ? &classes.at( who ) : nullptr;
				if ( to ) for ( const auto i : *to ) if ( std::find( entities[i].scripted.begin(), entities[i].scripted.end(), event.what ) == entities[i].scripted.end() ) entities[i].scripted.emplace_back( event.what );
			}
		}
		// what a scripted sequence plays on the NPCs it names (by name, else by class)
		if ( classname == "scripted_sequence" ) {
			const auto who = limen::string::lowercase( entity.text( "m_iszEntity" ) );
			const auto* to = named.count( who ) ? &named.at( who ) : classes.count( who ) ? &classes.at( who ) : nullptr;
			entity.actorModel = to && !to->empty() ? ext::valve::modelOfNpc( entities[to->front()] ) : limen::stl::string();
			if ( to ) for ( const auto i : *to ) for ( const char* key : { "m_iszIdle", "m_iszPlay", "m_iszPostIdle", "m_iszEntry", "m_iszCustomMove" } ) {
				const auto name = entity.text( key );
				if ( !name.empty() && std::find( entities[i].scripted.begin(), entities[i].scripted.end(), name ) == entities[i].scripted.end() ) entities[i].scripted.emplace_back( name );
			}
		}
		// a schedule's path: its goal, then each path_corner's target in turn until one comes again
		if ( classname == "aiscripted_schedule" ) {
			auto at = limen::string::lowercase( entity.text( "goalent" ) );
			while ( !at.empty() && named.count( at ) && entity.path.size() < 64 && std::find( entity.path.begin(), entity.path.end(), at ) == entity.path.end() ) {
				entity.path.emplace_back( at );
				const auto& next = entities[named.at( at ).front()];
				if ( limen::string::lowercase( next.text( "classname" ) ) != "path_corner" ) break;
				at = limen::string::lowercase( next.text( "target" ) );
			}
		}
	}
}
limen::stl::vector<limen::stl::string> ext::valve::clipsOf( const Entity& keys ) {
	limen::stl::vector<limen::stl::string> clips;
	const auto add = [&]( const limen::stl::string& clip ) { if ( !clip.empty() && std::find( clips.begin(), clips.end(), clip ) == clips.end() ) clips.emplace_back( clip ); };
	if ( !limen::string::lowercase( keys.text( "classname" ) ).starts_with( "prop_dynamic" ) ) return clips;
	add( keys.text( "DefaultAnim" ) );
	for ( const char* input : { "SetAnimation", "SetDefaultAnimation", "SetAnimationNoReset" } ) for ( const auto& clip : keys.parametersOf( input ) ) add( limen::string::trim( clip ) );
	return clips;
}
limen::stl::vector<int32_t> ext::valve::skinsOf( const Entity& keys ) {
	limen::stl::vector<int32_t> skins = { (int32_t) keys.number( "skin", 0.0 ) };
	for ( const auto& text : keys.parametersOf( "Skin" ) ) {
		char* end = nullptr;
		const long skin = std::strtol( text.c_str(), &end, 10 );
		if ( end != text.c_str() && skin >= 0 && std::find( skins.begin(), skins.end(), (int32_t) skin ) == skins.end() ) skins.emplace_back( (int32_t) skin );
	}
	return skins;
}

namespace {
	using Entity = ext::valve::Entity;
	using Builder = limen::description::Builder;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	constexpr uint32_t PLAYERS = 1; // trigger `who`

	// three numbers of a key, "p y r"
	pod::Vector3f triple( const Entity& keys, const char* name ) { return impl::triple( keys.text( name ) ); }
	// source's AngleVectors forward, cp cy, cp sy, -sp, in engine axes
	pod::Vector3f forward( float pitch, float yaw ) {
		pitch *= RAD; yaw *= RAD;
		return limen::vector::normalize( pod::Vector3f{ -( std::sin( yaw ) * std::cos( pitch ) ), -std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ) } );
	}
	// a door's or button's direction: movedir, else angle: -1 up, -2 down, else a yaw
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
	// travel along its direction: its size less 2 as source does, less its lip; source units
	float travel( const pod::Vector3f& way, const pod::Vector3f& size, float lip ) {
		const pod::Vector3f s = { std::abs( size.y ) - 2.0f, std::abs( size.z ) - 2.0f, std::abs( size.x ) - 2.0f }; // engine axes
		return std::abs( way.x * s.x ) + std::abs( way.y * s.y ) + std::abs( way.z * s.z ) - lip;
	}
	// turning axis: source z, else x for roll or y for pitch by a flag
	pod::Vector3f axisOf( int flags, int x, int y ) {
		pod::Vector3f axis = { 0, 0, 1 };
		if ( flags & x ) axis = { 1, 0, 0 };
		else if ( flags & y ) axis = { 0, 1, 0 };
		return impl::convertPos( axis, 1.0f );
	}
	// a file under sound/, else a sound script
	limen::stl::string sound( const limen::stl::string& key ) {
		size_t at = 0;
		while ( at < key.size() && limen::stl::string( "*#@<>^)($?!~%&}" ).find( key[at] ) != limen::stl::string::npos ) ++at; // source's playback prefixes
		const auto name = limen::string::trim( key.substr( at ) );
		if ( name.empty() ) return "";
		const auto lower = limen::string::lowercase( name );
		if ( lower.ends_with( ".wav" ) || lower.ends_with( ".mp3" ) || lower.ends_with( ".ogg" ) ) return "valve://sound/" + limen::string::replace( lower, "\\", "/" );
		return "script:" + name;
	}
	limen::stl::string buttonSound( int index ) { return index > 0 ? FMT_FORMAT( "script:Buttons.snd{}", index ) : limen::stl::string(); }
	// a sound set where there is one; true when set
	bool put( Builder& b, const char* name, const limen::stl::string& ref ) {
		if ( ref.empty() ) return false;
		b.set( name, ref );
		return true;
	}
	using ext::valve::boxed;
	using ext::valve::triggered;
	// a mover: massless, pushes what it meets, boxed by its brush model or else its mesh
	// what moves: its brush model's solids (the map's PHYSCOLLIDE, a hull of each), else a box of it
	void moving( Builder& b, Entity& keys, const pod::AABB* bounds, const limen::graph::ImportContext& import, const pod::Node& node ) {
		if ( keys.bodied ) return;
		keys.bodied = true;
		b.set( "physics.mass", 0.0f );
		if ( 0 <= node.mesh && node.mesh < (int32_t) import.model->meshes.size() && !limen::graph::colliderOf( *import.model, import.model->meshes[node.mesh] ).empty() ) { b.set( "physics.type", "hull" ); return; }
		b.set( "physics.type", "bounding box" );
		if ( bounds ) ::boxed( b, *bounds );
	}
	// a func_breakable's break sound by material, as source's Die
	limen::stl::string breakSound( int material ) {
		static const char* const SOUNDS[] = { "Breakable.Glass", "Breakable.Crate", "Breakable.Metal", "Breakable.Flesh", "Breakable.Concrete", "Breakable.Ceiling", "Breakable.Computer", "", "Breakable.Concrete", "Breakable.Flesh", "" };
		return 0 <= material && material < (int) ( sizeof( SOUNDS ) / sizeof( *SOUNDS ) ) && *SOUNDS[material] ? limen::stl::string( "script:" ) + SOUNDS[material] : limen::stl::string();
	}
	// static: its mesh, or a box of its brush model when it has no faces, nodraw
	void standing( Builder& b, Entity& keys, const pod::Node& node, const pod::AABB* bounds, const char* category ) {
		if ( keys.bodied ) return;
		keys.bodied = true;
		if ( node.mesh < 0 && bounds ) ::boxed( b, *bounds );
		else b.set( "physics.type", "mesh" );
		b.set( "physics.category", category );
		// (of clip brushes alone: only what walks meets it, not a shot nor a portal)
		if ( keys.clip ) { b.set( "physics.category", "clip" ); b.set( "physics.mask", "clip" ); }
	}
	// keys every func_door has: return wait, what opens it, its sounds; true if it has a sound
	bool doorKeys( const Entity& keys, Builder& b, int flags ) {
		float wait = (float) keys.number( "wait", 4.0 );
		if ( flags & 32 ) wait = -1.0f; // toggle: stays
		b.set( "mover.wait", wait );
		b.set( "mover.use", ( flags & 256 ) != 0 );
		b.set( "mover.touch", ( flags & 1024 ) != 0 );
		b.set( "mover.npcs", ( flags & 512 ) == 0 );
		b.set( "mover.locked", ( flags & 2048 ) != 0 );
		b.set( "mover.blockDamage", (float) keys.number( "dmg", 0.0 ) );
		b.set( "mover.forceClosed", keys.number( "forceclosed", 0.0 ) != 0.0 );
		b.set( "mover.loopSound", keys.number( "loopmovesound", 0.0 ) != 0.0 );
		if ( flags & 4096 ) return false; // silent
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
	// func_button, func_rot_button; true if it has a sound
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
	// what touches a trigger by flags: 1 players, 2 npcs, 4 pushables and 8 physics both as bodies with mass, 64 all; none: `otherwise`
	uint32_t whoOf( int flags, uint32_t otherwise ) { return ext::valve::triggeredBy( flags, otherwise ); }
}

// box of its brush model, metres about its origin
void ext::valve::boxed( Builder& b, const pod::AABB& bounds ) {
	const pod::Vector3f half = ( bounds.max - bounds.min ) * 0.5f;
	const pod::Vector3f extent = impl::convertPos( { std::max( half.x, 0.0f ), std::max( half.y, 0.0f ), std::max( half.z, 0.0f ) } );
	b.set( "physics.type", "bounding box" );
	b.set( "physics.center", impl::convertPos( ( bounds.min + bounds.max ) * 0.5f ) );
	b.set( "physics.extent", pod::Vector3f{ std::abs( extent.x ), std::abs( extent.y ), std::abs( extent.z ) } );
}
limen::stl::string ext::valve::gameOf( const limen::stl::string& file ) {
	const auto folderOf = []( limen::stl::string path ) {
		path = limen::string::replace( path, "\\", "/" );
		while ( !path.empty() && path.back() == '/' ) path.pop_back();
		if ( limen::string::lowercase( path ).ends_with( ".vpk" ) ) path = path.substr( 0, path.rfind( '/' ) ); // (an archive: the folder it is in)
		return limen::string::lowercase( path.substr( path.rfind( '/' ) + 1 ) );
	};
	if ( file.starts_with( "valve://" ) ) {
		const auto relative = file.substr( 8 );
		limen::stl::string prefix, rest;
		limen::io::splitUri( file, prefix, rest );
		limen::vfs::Lock mounted;
		for ( auto& mount : limen::vfs::mounts ) if ( mount.prefix == prefix && mount.exists && mount.exists( mount, relative ) ) return folderOf( mount.path );
		return "";
	}
	// a map of a folder (a scene's maps/, maybe a link into a game's): the folder its maps/ is in
	std::error_code error;
	auto path = std::filesystem::weakly_canonical( std::filesystem::path( file.c_str() ), error ).generic_string();
	if ( error ) path = file.c_str();
	const auto maps = path.rfind( "/maps/" );
	return maps == std::string::npos ? limen::stl::string() : folderOf( limen::stl::string( path.substr( 0, maps ).c_str() ) );
}
uint32_t ext::valve::triggeredBy( int flags, uint32_t otherwise ) {
	uint32_t who = (uint32_t) flags & ( 1 | 2 | 64 );
	if ( flags & ( 4 | 8 ) ) who |= 8;
	return who ? who : otherwise;
}
// a trigger brush: a box of its brush model, faces or not, passed through
void ext::valve::triggered( Builder& b, Entity& keys, int flags, const pod::AABB* bounds, uint32_t who ) {
	b.set( "trigger.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
	b.set( "trigger.who", who );
	const auto filter = keys.text( "filtername" );
	if ( !filter.empty() ) b.set( "trigger.filter", filter );
	b.behavior( "TriggerBehavior" );
	if ( keys.bodied ) return;
	keys.bodied = true;
	if ( bounds ) ext::valve::boxed( b, *bounds );
	else b.set( "physics.type", "bounding box" ); // of its mesh
	b.set( "physics.mass", 0.0f );
	b.set( "physics.category", "trigger" );
}

// Half-Life 2's (hl2_player.cpp, gamemovement.cpp, movevars_shared.cpp, baseplayer_shared.cpp): 190 units a second, 150 walking, 320 sprinting, a
// third of it crouched; sv_accelerate 10, sv_friction 4 of no less than sv_stopspeed 100; in the air 30 units a second of its way at
// sv_airaccelerate 10; a jump of 160 under sv_gravity 600; a step each 0.4 s, 0.3 from 220 units a second, none under 90; no head bob, no roll
// (sv_rollangle 0). Portal's has no suit, so it always walks (CHL2_Player::HandleSpeedChanges: 150), its air 60 units a second at 15
// (portal_gamemovement.cpp), and its steps come however slow (portal_player_shared.cpp)
void ext::valve::playerMovement( limen::description::Builder& b, bool portal ) {
	const float units = impl::sourceToMeters;
	b.behavior( "PlayerRulesBehavior" );
	b.set( "movement.move", ( portal ? 150.0f : 190.0f ) * units ).set( "movement.walk", 150.0f * units ).set( "movement.run", ( portal ? 150.0f : 320.0f ) * units );
	b.set( "movement.back", 1.0f ).set( "movement.side", 1.0f ).set( "movement.crouched", 1.0f / 3.0f );
	b.set( "movement.accelerate", 10.0f ).set( "movement.air accelerate", portal ? 15.0f : 10.0f ).set( "movement.air", portal ? 60.0f / 150.0f : 30.0f / 190.0f );
	b.set( "movement.friction", 4.0f ).set( "movement.stop", 100.0f * units );
	b.set( "movement.jump", pod::Vector3f{ 0.0f, 160.0f * units, 0.0f } ).set( "movement.step", 18.0f * units ).set( "movement.crouch", 36.0f * units );
	b.set( "physics.gravity", pod::Vector3f{ 0.0f, -600.0f * units, 0.0f } );
	b.set( "movement.steps.every", pod::Vector2f{ 0.4f, 0.3f } ).set( "movement.steps.stride", pod::Vector2f{ 0.0f, 0.0f } ).set( "movement.steps.least", portal ? 0.0f : 90.0f * units );
	b.set( "camera.bob.down", 0.0f ).set( "camera.bob.side", 0.0f ).set( "camera.bob.roll", 0.0f );
}

bool ext::valve::describesClass( const limen::stl::string& classname ) {
	return classname == "func_door" || classname == "func_door_rotating" || classname == "prop_door_rotating" || classname == "func_movelinear" || classname == "func_water_analog"
		|| classname == "func_button" || classname == "func_rot_button" || classname == "func_rotating" || classname == "func_brush" || classname == "func_monitor" || classname == "point_camera" || classname == "func_wall_toggle"
		|| classname == "logic_relay" || classname == "logic_timer" || classname == "math_counter" || classname == "logic_case" || classname == "logic_auto"
		|| classname.starts_with( "trigger_" ) || classname == "filter_activator_name" || classname == "filter_activator_class" || classname == "filter_multi"
		|| classname == "filter_combineball_type" || classname == "func_tracktrain" || classname == "func_train" || classname == "path_track" || classname == "path_corner"
		|| classname == "light" || classname == "light_spot" || classname == "light_dynamic" || classname == "light_environment" || classname == "ambient_generic"
		|| classname == "func_breakable" || classname.starts_with( "prop_physics" ) || classname == "env_sprite" || classname == "env_glow" || classname == "info_particle_system" || classname == "env_tonemap_controller" || classname == "logic_choreographed_scene"
		|| classname == "env_shake" || classname == "env_fade" || classname == "env_hudhint" || classname == "logic_autosave"
		|| classname == "phys_ballsocket" || classname == "phys_constraint" || classname == "phys_hinge" || classname == "phys_slideconstraint" || classname == "phys_lengthconstraint"
		|| classname == "phys_spring" || classname == "phys_ragdollconstraint" || classname == "phys_motor" || classname == "point_template" || classname == "env_entity_maker" || classname == "npc_template_maker"
		|| classname == "logic_collision_pair" || classname == "env_microphone" || classname == "env_global" || classname == "info_node_hint" || classname == "info_npc_spawn_destination" || classname == "ai_goal_actbusy" || classname == "ai_goal_actbusy_queue" || classname == "ai_goal_follow" || classname == "point_viewcontrol" || classname == "scripted_sequence" || classname == "aiscripted_schedule"
		|| classname == "env_texturetoggle" || classname == "material_modify_control" || classname == "env_soundscape" || classname == "env_soundscape_triggerable"
		|| classname == "keyframe_rope" || classname == "move_rope"
		|| ext::valve::portal::describesClass( classname ) || ext::valve::describesNpc( classname );
}

bool ext::valve::describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& keys, const pod::AABB* bounds, bool touched ) {
	if ( keys.keys.empty() ) return false;
	const auto classname = keys.text( "classname" );
	if ( !describesClass( classname ) && !touched ) return false;
	auto& b = limen::graph::builderOf( import, node );
	const int flags = (int) keys.number( "spawnflags", 0.0 );
	const float units = impl::sourceToMeters;
	const pod::Vector3f extent = bounds ? bounds->max - bounds->min : pod::Vector3f{};
	const pod::Vector3f* size = bounds ? &extent : NULL;
	bool voiced = false; // a mover, button or follower sound: AudioEmitterBehavior
	// a game's own first (Portal's: portal.cpp)
	if ( ext::valve::portal::describeClass( import, node, keys, bounds, b, flags ) ) return true;
	// the rest's rules for their player: Half-Life 2's way of moving (the world is the importer's)
	if ( classname == "worldspawn" ) {
		if ( !ext::valve::portal::game( import ) ) ext::valve::playerMovement( b, false );
		return false;
	}
	if ( ext::valve::describeNpc( import, node, keys, bounds, b, flags ) ) return true;

	// a switched or patterned light: named, styled, patterned or initially dark; the sun only when switched
	// its pattern is a style's letters, styles 1-12 as in its lightmaps, else `pattern`, else its default style's
	// a named light's lightmap layer is its style from 32. light_dynamic starts lit, its flag 1 is not `Initially Dark`, and is in no lightmap
	if ( classname == "light" || classname == "light_spot" || classname == "light_dynamic" || classname == "light_environment" ) {
		const bool dynamic = classname == "light_dynamic";
		if ( dynamic ) b.set( "light.dynamic", true ); // (in no lightmap: it lights the lightmapped world itself, as a light that moves does)
		const int style = (int) keys.number( "style", 0.0 );
		const auto pattern = limen::string::lowercase( keys.text( "pattern" ) );
		const bool dark = !dynamic && ( flags & 1 );
		if ( classname == "light_environment" ? style < 32 : ( keys.text( "targetname" ).empty() && style == 0 && pattern.empty() && !dark ) ) return false;
		b.set( "lightControl.on", !dark );
		limen::stl::string letters = pattern;
		if ( letters.empty() ) letters = limen::lightmap::pattern( style >= 32 ? (int) keys.number( "defaultstyle", 0.0 ) : style );
		b.set( "lightControl.pattern", letters.empty() ? limen::stl::string( "m" ) : letters );
		if ( style >= 32 && !dynamic ) b.set( "lightControl.layer", (int32_t) style );
		b.behavior( "LightControlBehavior" );
		return true;
	}
	// a placed sound: volume `health` 0-10, `pitch` 100 is unchanged, heard to its radius; flags 1 everywhere, 16 initially silent
	// 32 not looped: once per trigger, never at start, since source autostarts only looping sounds
	if ( classname == "ambient_generic" ) {
		const bool once = ( flags & 32 ) != 0;
		b.set( "ambientSound.sound", ::sound( keys.text( "message" ) ) );
		b.set( "ambientSound.on", !( flags & 16 ) && !once );
		b.set( "ambientSound.loop", once ? "no" : "auto" );
		b.set( "ambientSound.spatial", ( flags & 1 ) == 0 );
		b.set( "ambientSound.volume", std::clamp( (float) keys.number( "health", 10.0 ) / 10.0f, 0.0f, 1.0f ) );
		b.set( "ambientSound.pitch", std::clamp( (float) keys.number( "pitch", 100.0 ), 1.0f, 255.0f ) / 100.0f );
		b.set( "ambientSound.radius", std::max( 0.0f, (float) keys.number( "radius", 1250.0 ) ) * units );
		// (its radius is its soundlevel, over its script's: 40 dB at 36 units, plus 20 log10 of its radius over 36, so heard whole to a tenth of it)
		b.set( "ambientSound.reference", std::max( 0.0f, (float) keys.number( "radius", 1250.0 ) ) * units * 0.1f );
		b.set( "ambientSound.fade", pod::Vector2f{ std::clamp( (float) keys.number( "fadein", 0.0 ), 0.0f, 100.0f ), std::clamp( (float) keys.number( "fadeout", 0.0 ), 0.0f, 100.0f ) } );
		b.set( "ambientSound.volumeUnits", 0.1f );
		b.set( "ambientSound.pitchUnits", 0.01f );
		if ( !keys.text( "SourceEntityName" ).empty() ) b.set( "ambientSound.from", keys.text( "SourceEntityName" ) ); // (a radio's music going where it is carried)
		b.behavior( "AmbientSoundBehavior" );
		ext::valve::sounding( b );
		return true;
	}
	// a sprite (env_sprite; env_glow its other name): its picture (a .spr is its material sprites/<name>.vmt), `scale` a texel's units, `rendercolor` and
	// `renderamt` its colour and alpha, `framerate` its frames a second; rendermode 3, 5, 9 added to what is behind, 3 and 9 (glows) over what is in front
	// of them while their middle is seen (Source's pixel visibility); on unless named without flag 1
	if ( classname == "env_sprite" || classname == "env_glow" ) {
		auto model = limen::string::lowercase( limen::string::replace( keys.text( "model" ), "\\", "/" ) );
		if ( model.empty() ) return false;
		if ( model.ends_with( ".spr" ) ) model = model.substr( 0, model.size() - 4 ) + ".vmt";
		if ( !model.starts_with( "materials/" ) ) model = "materials/" + model;
		const float scale = (float) keys.number( "scale", 1.0 );
		pod::Vector4f color = { 1, 1, 1, std::clamp( (float) keys.number( "renderamt", 255.0 ) / 255.0f, 0.0f, 1.0f ) };
		if ( const auto rgb = limen::string::split( keys.text( "rendercolor" ), " " ); rgb.size() >= 3 ) for ( size_t i = 0; i < 3; ++i ) color[i] = std::clamp( (float) std::atof( rgb[i].c_str() ) / 255.0f, 0.0f, 1.0f );
		const int mode = (int) keys.number( "rendermode", 0.0 );
		b.set( "sprite.image", "valve://" + model );
		b.set( "sprite.texel", ( scale > 0.0f ? scale : 1.0f ) * units );
		b.set( "sprite.color", color );
		b.set( "sprite.fps", std::max( 0.0f, (float) keys.number( "framerate", 10.0 ) ) );
		b.set( "sprite.blend", (uint8_t) ( mode == 3 || mode == 5 || mode == 9 ? limen::renderer::WorldSprite::ADDITIVE : limen::renderer::WorldSprite::ALPHA ) );
		if ( mode == 3 || mode == 9 ) b.set( "sprite.glow", true );
		b.set( "sprite.on", keys.text( "targetname" ).empty() || ( flags & 1 ) != 0 );
		b.behavior( "SpriteBehavior" );
		return true;
	}
	// a particle system (the game's PCFs: limen::particles::effect, the addon's), on as it starts with `start_active`; Start, Stop as the engine's
	if ( classname == "info_particle_system" ) {
		const auto effect = keys.text( "effect_name" );
		if ( effect.empty() ) return false;
		b.set( "particles.effect", effect );
		b.set( "particles.emitting", keys.number( "start_active", 0.0 ) != 0.0 );
		b.behavior( "ParticleEmitterBehavior" );
		return true;
	}
	// breakables: health, none or flag 1 breaks only by Break; impacts hurt unless 0x400, 0x200 breaks on the first, scaled by physdamagescale
	// a func_breakable has its material's sound; a physics prop only with a health key, model prop data unread, at source's prop scale, silent
	if ( classname == "func_breakable" || classname.starts_with( "prop_physics" ) ) {
		const bool prop = classname != "func_breakable";
		const float health = std::max( 0.0f, (float) keys.number( "health", 0.0 ) );
		if ( prop && health <= 0.0f ) return false;
		const bool triggered = !prop && ( flags & 1 );
		b.set( "breakable.impact", !triggered && !( flags & 0x400 ) );
		b.set( "breakable.immediate", !prop && ( flags & 0x200 ) );
		const double scale = keys.number( "physdamagescale", prop ? 0.1 : 1.0 );
		b.set( "breakable.scale", (float) ( scale == 0.0 ? 1.0 : scale ) );
		::put( b, "breakable.sound", prop ? limen::stl::string() : ::breakSound( (int) keys.number( "material", 0.0 ) ) );
		b.set( "health.health", triggered ? 0.0f : health );
		b.behavior( "HealthBehavior" );
		b.behavior( "BreakableBehavior" );
		ext::valve::sounding( b );
		if ( !prop ) ::standing( b, keys, node, bounds, "static" );
		// (glass, 0, and unbreakable glass, 7: CONTENTS_WINDOW, not in MASK_BLOCKLOS)
		if ( const double material = keys.number( "material", 0.0 ); !prop && ( material == 0.0 || material == 7.0 ) ) b.set( "physics.see through", true );
		return true;
	}

	// slides between two places: func_door, func_movelinear, func_water_analog
	if ( classname == "func_door" || classname == "func_movelinear" || classname == "func_water_analog" ) {
		const auto way = ::wayOf( keys );
		b.set( "mover.mode", "slide" );
		b.set( "mover.direction", way );
		b.set( "mover.units", units );
		float distance = -1.0f; // unknown: measured from its body
		if ( classname == "func_door" ) {
			const float lip = (float) keys.number( "lip", 0.0 );
			b.set( "mover.lip", lip * units );
			if ( size ) distance = std::max( 0.0f, ::travel( way, *size, lip ) ) * units;
			b.set( "mover.speed", (float) ( keys.number( "speed", 100.0 ) == 0.0 ? 100.0 : keys.number( "speed", 100.0 ) ) * units );
			voiced |= ::doorKeys( keys, b, flags );
			// starts open: moved there, the map places it shut
			if ( ( keys.number( "spawnpos", 0.0 ) == 1.0 || ( flags & 1 ) ) && distance > 0.0f ) {
				keys.placed = b.draft().transform;
				b.position( b.draft().transform.position + way * distance );
				b.set( "mover.position", 1.0f );
			}
		} else {
			// the map places it at `startposition` of its travel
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
		// flag 8 not solid (doors.cpp's SF_DOOR_PASSABLE, func_movelinear.cpp's SF_MOVELINEAR_NOTSOLID: nothing meets it, nor a shot or a portal's)
		if ( classname == "func_water_analog" ) {} // (water is a volume)
		else if ( flags & 8 ) { b.set( "physics.type", "none" ); keys.bodied = true; }
		else ::moving( b, keys, bounds, import, node );
	}
	// turns about its origin between two facings
	else if ( classname == "func_door_rotating" ) {
		const auto axis = ::axisOf( flags, 64, 128 );
		// negated: source's axes are mirrored against the engine's
		float angle = -(float) keys.number( "distance", 90.0 );
		if ( flags & 2 ) angle = -angle;
		b.set( "mover.mode", "rotate" );
		b.set( "mover.axis", axis );
		b.set( "mover.turnSpeed", (float) ( keys.number( "speed", 100.0 ) == 0.0 ? 100.0 : keys.number( "speed", 100.0 ) ) );
		b.set( "mover.swing", ( flags & 16 ) ? "fixed" : "away" );
		b.set( "mover.units", units );
		voiced |= ::doorKeys( keys, b, flags );
		// starts open: turned open and its angle flipped, as source swaps its two facings
		if ( flags & 1 ) {
			keys.placed = b.draft().transform;
			b.orientation( limen::vector::normalize( limen::quaternion::multiply( limen::quaternion::axisAngle( axis, angle * RAD ), b.draft().transform.orientation ) ) );
			angle = -angle;
		}
		b.set( "mover.angle", angle );
		b.behavior( "MoverBehavior" );
		if ( flags & 8 ) { b.set( "physics.type", "none" ); keys.bodied = true; } // (passable, as func_door's)
		else ::moving( b, keys, bounds, import, node );
	}
	// a model's door, hinged at its origin about its own up
	else if ( classname == "prop_door_rotating" ) {
		const auto axis = limen::vector::normalize( limen::quaternion::rotate( b.draft().transform.orientation, pod::Vector3f{ 0, 1, 0 } ) );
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
		// unset: the stock door's; hardware sounds live in its model and are not read
		const auto soundOr = [&]( const char* name, const char* otherwise ) { const auto s = ::sound( keys.text( name ) ); return s.empty() ? limen::stl::string( otherwise ) : s; };
		voiced |= ::put( b, "mover.sounds.opening", soundOr( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		voiced |= ::put( b, "mover.sounds.closing", soundOr( "soundmoveoverride", "valve://sound/doors/default_move.wav" ) );
		voiced |= ::put( b, "mover.sounds.open", soundOr( "soundopenoverride", "" ) );
		voiced |= ::put( b, "mover.sounds.closed", soundOr( "soundcloseoverride", "valve://sound/doors/default_stop.wav" ) );
		voiced |= ::put( b, "mover.sounds.locked", soundOr( "soundlockedoverride", "valve://sound/doors/default_locked.wav" ) );
		voiced |= ::put( b, "mover.sounds.unlocked", soundOr( "soundunlockedoverride", "" ) );
		// starts open forward or back: turned there
		const int spawnpos = (int) keys.number( "spawnpos", 0.0 );
		if ( spawnpos == 1 || spawnpos == 2 ) {
			if ( spawnpos == 2 ) angle = -angle;
			keys.placed = b.draft().transform;
			b.orientation( limen::vector::normalize( limen::quaternion::multiply( limen::quaternion::axisAngle( axis, angle * RAD ), b.draft().transform.orientation ) ) );
			b.set( "mover.position", 1.0f );
		}
		b.set( "mover.angle", angle );
		b.behavior( "MoverBehavior" ); // its body is the prop model's
		b.set( "holdable", false );
		keys.holdable = true;
	}
	// a pressed brush, sliding or turning, or still with Don't move
	else if ( classname == "func_button" || classname == "func_rot_button" ) {
		const bool rotating = classname == "func_rot_button";
		voiced |= ::buttonKeys( keys, b, flags, rotating || ( flags & 1024 ) != 0 ); // a func_button is usable only with its flag, a lever always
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
				if ( distance < 1.0f ) moves = false; // under a unit: still
			}
		}
		if ( moves ) {
			b.set( "mover.wait", -1.0f ); // the button brings it back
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
		::moving( b, keys, bounds, import, node );
	}
	// spins
	else if ( classname == "func_rotating" ) {
		b.set( "rotator.axis", ::axisOf( flags, 4, 8 ) );
		b.set( "rotator.speed", (float) keys.number( "maxspeed", 100.0 ) );
		b.set( "rotator.on", ( flags & 1 ) != 0 );
		b.set( "rotator.reverse", ( flags & 2 ) != 0 );
		// with Acc/Dcc, full speed after 0.5 s over its friction: a fifth of it per tenth of a second
		double friction = keys.number( "fanfriction", 20.0 ) / 100.0;
		if ( friction <= 0.0 ) friction = 1.0;
		b.set( "rotator.spinUp", ( flags & 16 ) ? (float) ( 0.5 / friction ) : 0.0f );
		b.set( "rotator.blockDamage", (float) keys.number( "dmg", 0.0 ) );
		const bool sounded = ::put( b, "rotator.sound", ::sound( keys.text( "message" ) ) );
		b.behavior( "RotatorBehavior" );
		if ( sounded ) ext::valve::sounding( b );
		::standing( b, keys, node, bounds, ( flags & 64 ) ? "trigger" : "static" ); // 64: not solid
	}
	// turned off and on; a monitor is a brush that shows its target camera's feed (Func_Monitor.cpp: SetCamera)
	else if ( classname == "func_brush" || classname == "func_monitor" || classname == "func_wall_toggle" ) {
		if ( classname == "func_monitor" ) {
			b.set( "screen.camera", keys.text( "target" ) );
			b.behavior( "ScreenBehavior" );
		}
		if ( classname == "func_brush" || classname == "func_monitor" ) {
			b.set( "brush.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
			const int solidity = (int) keys.number( "Solidity", 0.0 );
			b.set( "brush.solidity", solidity == 1 ? "never" : solidity == 2 ? "always" : "normal" );
		} else b.set( "brush.enabled", ( flags & 1 ) == 0 );
		b.behavior( "BrushBehavior" );
		::standing( b, keys, node, bounds, "static" );
	}
	// what drives the exposure by I/O: the scene's adaptation and the bloom's strength (it has no keys)
	else if ( classname == "env_tonemap_controller" ) b.behavior( "ExposureControlBehavior" );
	// the player's view shaken (shake.cpp: its amplitude units the view moves, a quarter of them degrees rolled; flag 1 everywhere), the screen faded
	// (flag 1 from its colour, 8 kept), a hint shown (its message a localised token's: hint_use_items)
	else if ( classname == "env_shake" ) {
		b.set( "shake.amplitude", (float) keys.number( "amplitude", 4.0 ) * units );
		b.set( "shake.frequency", (float) keys.number( "frequency", 2.5 ) );
		b.set( "shake.duration", (float) keys.number( "duration", 1.0 ) );
		b.set( "shake.radius", (float) keys.number( "radius", 500.0 ) * units );
		b.set( "shake.everywhere", ( flags & 1 ) != 0 );
		b.behavior( "ShakeBehavior" );
	}
	else if ( classname == "env_fade" ) {
		const auto color = ::triple( keys, "rendercolor" );
		b.set( "fade.color", pod::Vector4f{ color.x / 255.0f, color.y / 255.0f, color.z / 255.0f, (float) keys.number( "renderamt", 255.0 ) / 255.0f } );
		b.set( "fade.duration", (float) keys.number( "duration", 2.0 ) );
		b.set( "fade.hold", (float) keys.number( "holdtime", 0.0 ) );
		b.set( "fade.in", ( flags & 1 ) != 0 );
		b.set( "fade.stays", ( flags & 8 ) != 0 );
		b.behavior( "FadeBehavior" );
	}
	// the player's view taken (point_viewcontrol): it sees from it while it is enabled, held where it is (flag 4); fixed to the attachment of what it
	// is under the map sends it to (SetParentAttachment: a waking body's eyes, vehicle_driver_eyes), else where it is
	else if ( classname == "point_viewcontrol" ) {
		b.behavior( "ViewpointBehavior" );
		b.set( "viewpoint.holds", ( flags & 4 ) != 0 );
		limen::stl::vector<ext::valve::Attachment> attachments;
		const auto sent = keys.parametersOf( "SetParentAttachment" );
		if ( !sent.empty() && !keys.parentModel.empty() && ext::valve::mdlAttachments( "valve://" + keys.parentModel, attachments ) ) {
			for ( const auto& a : attachments ) if ( limen::string::lowercase( a.name ) == limen::string::lowercase( limen::string::trim( sent.front() ) ) && !a.bone.empty() ) {
				b.set( "viewpoint.node", a.bone ).set( "viewpoint.offset", a.position ).set( "viewpoint.turn", a.turn );
				break;
			}
		}
	}
	// a scripted sequence (ai_scriptedsequence.cpp): a cue for the NPC it names (m_iszEntity, within m_flRadius) that goes there (m_fMoveTo 1 walks,
	// 2 runs, 3 a custom move: walks, 4 teleports, 5 turns to face as it faces), plays its action (m_iszPlay, looped where it says) between
	// OnBeginSequence and OnEndSequence and its post idle after (m_iszPostIdle, looped by flag 256, else once), while it waits loops its idle
	// (m_iszIdle: from its start, Source grabbing the NPC as it spawns, unless flag 16 begins it then); flag 4 again, 64 its NPC heeds nothing
	// else (a bid over a fight's); the next one begun as it ends (m_iszNextScript)
	else if ( classname == "scripted_sequence" ) {
		using Step = limen::PerformBehavior::Step;
		const auto step = []( const char* kind, const limen::stl::string& what = "", float number = 0.0f ) { Step s; s.kind = kind; s.what = what; s.number = number; return s; };
		limen::stl::vector<Step> way;
		const int32_t move = (int32_t) keys.number( "m_fMoveTo", 0.0 );
		if ( move == 1 || move == 2 || move == 3 ) { way.emplace_back( step( "goto", "!cue", move == 2 ? 1.0f : 0.0f ) ); way.emplace_back( step( "align", "!cue" ) ); }
		else if ( move == 4 ) way.emplace_back( step( "teleport", "!cue" ) );
		else if ( move == 5 ) way.emplace_back( step( "align", "!cue" ) );
		const auto idle = keys.text( "m_iszIdle" ), action = keys.text( "m_iszPlay" ), after = keys.text( "m_iszPostIdle" );
		limen::PerformBehavior::Scene scene;
		scene.name = keys.text( "targetname", "scripted_sequence" );
		scene.priority = ( flags & 64 ) ? 90.0f : 45.0f;
		scene.steps = way;
		scene.steps.emplace_back( step( "cue", "OnBeginSequence" ) );
		// its action played up to each of its script events (SCRIPT_EVENT_FIREEVENT: OnScriptEventXX), each fired as it comes, then the rest
		limen::stl::vector<ext::valve::Sequence> sequences;
		const ext::valve::Sequence* played = nullptr;
		if ( !action.empty() && !keys.actorModel.empty() && ext::valve::mdlSequences( "valve://" + keys.actorModel, sequences ) )
			for ( const auto& s : sequences ) if ( limen::string::lowercase( s.name ) == limen::string::lowercase( action ) ) played = &s;
		if ( !action.empty() && keys.number( "m_bLoopActionSequence", 0.0 ) != 0.0 ) scene.steps.emplace_back( step( "loop", action ) );
		else if ( !action.empty() && played && !played->fired.empty() ) {
			auto fired = played->fired;
			std::sort( fired.begin(), fired.end(), []( const auto& a, const auto& b ) { return a.seconds < b.seconds; } );
			float at = 0.0f;
			for ( size_t i = 0; i < fired.size(); ++i ) {
				const float until = std::max( fired[i].seconds, at + 0.001f );
				scene.steps.emplace_back( i == 0 ? step( "play", action, until ) : step( "wait", "", until - at ) );
				scene.steps.emplace_back( step( "cue", FMT_FORMAT( "OnScriptEvent{:02}", fired[i].number ) ) );
				at = until;
			}
			if ( played->seconds > at ) scene.steps.emplace_back( step( "wait", "", played->seconds - at ) );
		} else if ( !action.empty() ) scene.steps.emplace_back( step( "play", action ) );
		scene.steps.emplace_back( step( "cue", "OnEndSequence" ) );
		if ( !after.empty() ) scene.steps.emplace_back( step( ( flags & 256 ) ? "loop" : "play", after ) );
		limen::PerformBehavior::Scene waiting = scene;
		waiting.steps = way;
		if ( !idle.empty() ) waiting.steps.emplace_back( step( "loop", idle ) );
		b.behavior( "CueBehavior" );
		b.set( "cue.who", keys.text( "m_iszEntity" ) ).set( "cue.within", (float) keys.number( "m_flRadius", 0.0 ) * units );
		b.set( "cue.scene", scene ).set( "cue.waiting", waiting );
		b.set( "cue.again", ( flags & 4 ) != 0 ).set( "cue.start", ( flags & 16 ) != 0 ).set( "cue.waits", !idle.empty() && !( flags & 16 ) );
		if ( const auto next = keys.text( "m_iszNextScript" ); !next.empty() ) { limen::io::Link link; link.relation = "OnEndSequence"; link.target = next; link.input = "BeginSequence"; keys.outputs.emplace_back( link ); }
	}
	// an act busy hint (info_node_hint naming one of actbusy.txt's): a spot an NPC keeps busy at, going there, turning as it faces, playing its way in
	// once and its busy over and over
	else if ( const auto* busy = classname == "info_node_hint" ? ext::valve::actBusyOf( keys.text( "hintactivity" ) ) : nullptr ) {
		using Step = limen::PerformBehavior::Step;
		const auto step = []( const char* kind, const limen::stl::string& what = "", float number = 0.0f ) { Step s; s.kind = kind; s.what = what; s.number = number; return s; };
		limen::PerformBehavior::Scene scene;
		scene.name = keys.text( "hintactivity" );
		scene.priority = 40.0f; // (a fight's over it: Source's act busy breaks out when threatened)
		scene.steps = { step( "goto", "!cue" ), step( "align", "!cue" ) };
		if ( !busy->entry.empty() ) scene.steps.emplace_back( step( "play", busy->entry ) );
		scene.steps.emplace_back( step( "loop", busy->busy ) );
		if ( !busy->exit.empty() ) scene.steps.emplace_back( step( "play", busy->exit ) ); // (its way out, as its time is up)
		b.behavior( "BusySpotBehavior" );
		b.set( "busySpot.scene", scene ).set( "busySpot.time", pod::Vector2f{ busy->least, busy->most } );
	}
	// a way out (an exit hint, HINT_NPC_EXIT_POINT 903): where an act busy goal sends one off to leave the world
	else if ( classname == "info_node_hint" && keys.number( "hinttype", 0.0 ) == 903.0 ) {
		b.behavior( "BusySpotBehavior" );
		b.set( "busySpot.exit", true );
	}
	// an act busy goal (ai_goal_actbusy): the NPCs it names (actor) set busy at the act busy hints near them (busysearchrange) as it is activated
	else if ( classname == "ai_goal_actbusy" || classname == "ai_goal_actbusy_queue" ) {
		b.behavior( "BusyBehavior" );
		b.set( "busy.who", keys.text( "actor" ) ).set( "busy.within", (float) keys.number( "busysearchrange", 2048.0 ) * units );
		b.set( "busy.start", keys.number( "StartActive", 0.0 ) != 0.0 );
		// a queue (ai_goal_actbusy_queue): its nodes (node01..node20) front first, its exit (node_exit), moved up by itself between its min and max
		// move times
		if ( classname == "ai_goal_actbusy_queue" ) {
			limen::stl::vector<limen::stl::string> queue;
			for ( int i = 1; i <= 20; ++i ) if ( const auto node = keys.text( FMT_FORMAT( "node{:02}", i ) ); !node.empty() ) queue.emplace_back( node );
			b.set( "busy.queue", queue ).set( "busy.exit", keys.text( "node_exit" ) );
			if ( const float most = (float) keys.number( "max_move_time", 0.0 ); most > 0.0f ) b.set( "busy.every", pod::Vector2f{ (float) keys.number( "min_move_time", 0.0 ), most } );
		}
	}
	// a follow goal (ai_goal_follow): the NPCs it names (actor) follow its goal (none: the player) as it is activated
	else if ( classname == "ai_goal_follow" ) {
		b.behavior( "FollowGoalBehavior" );
		b.set( "followGoal.who", keys.text( "actor" ) ).set( "followGoal.leader", keys.text( "goal" ) ).set( "followGoal.start", keys.number( "StartActive", 0.0 ) != 0.0 );
	}
	// an AI scripted schedule (ai_scriptedschedule.cpp): a cue for the NPC it names that, as StartSchedule tells it, walks (schedule 1) or runs (2)
	// to its goal, takes it as its enemy (3) and runs to it (6), or walks (4) or runs (5) along its path (its goal's path_corners); as hard to
	// interrupt as it says (interruptability 0 anything, 1 hurt or dying, 2 dying alone: a bid over a fight's)
	else if ( classname == "aiscripted_schedule" ) {
		using Step = limen::PerformBehavior::Step;
		const auto step = []( const char* kind, const limen::stl::string& what = "", float number = 0.0f ) { Step s; s.kind = kind; s.what = what; s.number = number; return s; };
		const int32_t schedule = (int32_t) keys.number( "schedule", 1.0 );
		const auto goal = keys.text( "goalent" );
		limen::PerformBehavior::Scene scene;
		scene.name = keys.text( "targetname", "aiscripted_schedule" );
		scene.priority = keys.number( "interruptability", 0.0 ) > 0.0 ? 90.0f : 45.0f;
		if ( schedule == 3 || schedule == 6 ) scene.steps.emplace_back( step( "enemy", goal ) );
		if ( schedule == 1 || schedule == 2 || schedule == 6 ) scene.steps.emplace_back( step( "goto", goal, schedule == 1 ? 0.0f : 1.0f ) );
		if ( schedule == 4 || schedule == 5 ) for ( const auto& corner : keys.path ) scene.steps.emplace_back( step( "goto", corner, schedule == 5 ? 1.0f : 0.0f ) );
		scene.steps.emplace_back( step( "cue", "OnScheduleDone" ) );
		b.behavior( "CueBehavior" );
		b.set( "cue.who", keys.text( "m_iszEntity" ) ).set( "cue.within", (float) keys.number( "m_flRadius", 0.0 ) * units );
		b.set( "cue.scene", scene ).set( "cue.again", true );
	}
	else if ( classname == "env_hudhint" ) {
		const auto message = keys.text( "message" );
		const auto localized = message.empty() ? limen::stl::string() : ext::valve::localized( "#" + message );
		b.set( "hint.text", localized.empty() ? message : localized );
		b.set( "hint.seconds", 13.0f ); // (UTIL_HudHintText's KeyHintMessageShow fades it out from 12 s over 1 s)
		b.behavior( "HintBehavior" );
	}
	// a choreographed scene: its SceneFile's lines and triggers as a timeline (ext::valve::scene), played by Start
	else if ( classname == "logic_choreographed_scene" ) {
		b.set( "timeline.file", keys.text( "SceneFile" ) );
		limen::stl::vector<limen::stl::string> targets;
		for ( int i = 1; i <= 8; ++i ) targets.emplace_back( keys.text( FMT_FORMAT( "target{}", i ) ) );
		while ( !targets.empty() && targets.back().empty() ) targets.pop_back();
		if ( !targets.empty() ) b.set( "timeline.targets", targets );
		b.behavior( "TimelineBehavior" );
	}
	// relays its input: flag 1 once, as source removes it; flag 2 refires at once, else after its last output
	else if ( classname == "logic_relay" ) {
		b.set( "relay.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.set( "relay.once", ( flags & 1 ) != 0 );
		b.set( "relay.refire", ( flags & 2 ) ? "fast" : "wait" );
		b.behavior( "RelayBehavior" );
	}
	// OnTimer every RefireTime, at least 0.01, or a random time between its bounds; flag 1: High and Low by turns
	else if ( classname == "logic_timer" ) {
		b.set( "timer.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.set( "timer.interval", std::max( 0.01f, (float) keys.number( "RefireTime", 0.0 ) ) );
		if ( keys.number( "UseRandomTime", 0.0 ) != 0.0 ) b.set( "timer.random", pod::Vector2f{ (float) keys.number( "LowerRandomBound", 0.0 ), (float) keys.number( "UpperRandomBound", 0.0 ) } );
		b.set( "timer.oscillate", ( flags & 1 ) != 0 );
		b.behavior( "TimerBehavior" );
	}
	// a number between its bounds; source's starts whole
	else if ( classname == "math_counter" ) {
		b.set( "counter.value", (float) (int) keys.number( "startvalue", 0.0 ) );
		b.set( "counter.min", (float) keys.number( "min", 0.0 ) );
		b.set( "counter.max", (float) keys.number( "max", 0.0 ) );
		b.set( "counter.enabled", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.behavior( "CounterBehavior" );
	}
	// Case01 to Case16 up to the last set one, unset ones empty
	else if ( classname == "logic_case" ) {
		limen::stl::vector<limen::stl::string> cases;
		for ( int i = 1; i <= 16; ++i ) {
			const auto value = keys.text( FMT_FORMAT( "Case{:02}", i ) );
			if ( value.empty() ) continue;
			cases.resize( i );
			cases[i - 1] = value;
		}
		b.set( "case.cases", cases );
		b.behavior( "CaseBehavior" );
	}
	// a global state (env_global): a quest bit of its name, turned on and off, set to its initial state as the map starts (flag 1; its "dead", 2, off)
	else if ( classname == "env_global" ) {
		b.set( "quest.name", keys.text( "globalstate" ) ).set( "quest.value", (int32_t) 1 );
		if ( flags & 1 ) b.set( "quest.initial", keys.number( "initialstate", 0.0 ) == 1.0 ? (int32_t) 1 : (int32_t) 0 );
		b.behavior( "QuestBitBehavior" );
	}
	// fires at map start; flag 1 removes it once fired
	else if ( classname == "logic_auto" ) {
		b.set( "auto.remove", ( flags & 1 ) != 0 );
		const auto global = keys.text( "globalstate" );
		if ( !global.empty() ) b.set( "auto.globalState", global );
		b.behavior( "AutoBehavior" );
	}
	// retriggers after its wait: 0 is source's 0.2, below 0 once
	// a level change: its map, the player carried over by its landmark (triggers.cpp's CChangeLevel; flag 2: by ChangeLevel only)
	else if ( classname == "trigger_changelevel" ) {
		::triggered( b, keys, flags, bounds, ::PLAYERS );
		b.set( "levelChange.map", keys.text( "map" ) );
		b.set( "levelChange.landmark", keys.text( "landmark" ) );
		b.set( "levelChange.landmarkKind", "info_landmark" ); // (its trigger_transition is named as it is: Source's FindLandmark takes the info_landmark)
		b.set( "levelChange.touch", ( flags & 2 ) == 0 );
		b.behavior( "LevelChangeBehavior" );
	}
	// the game saved by I/O (logic_autosave's Save, SaveDangerous)
	else if ( classname == "logic_autosave" ) b.behavior( "AutosaveBehavior" );
	// entities made again by I/O (point_template.cpp): its Template01..16 taken out unless flag 1, named as they are with flag 2 (its descriptions of
	// them: ext::valve::gatherTemplates)
	// makes NPCs of its template NPC (monstermaker.cpp's CTemplateNPCMaker): `TemplateName` (an NPC flagged 2048, taken out as the map starts),
	// MaxNPCCount in all (flag 32 no end), MaxLiveChildren alive at once, one at once and each SpawnFrequency seconds while on (-1: as soon as
	// its live ones allow), StartDisabled
	// its places (DestinationGroup: info_npc_spawn_destinations) by its criteria (CriterionVisibility 0 seen, 1 unseen, 2 any; CriterionDistance 0
	// nearest, 1 farthest, 2 any); none while the player sees it (flag 128); OnSpawnNPC as the maker's OnEntitySpawned
	else if ( classname == "npc_template_maker" ) {
		b.set( "template.originals", limen::stl::vector<limen::stl::string>{ keys.text( "TemplateName" ) } );
		b.behavior( "TemplateBehavior" ).behavior( "MakerBehavior" );
		b.set( "maker.count", ( flags & 32 ) ? 0u : (uint32_t) std::max( 1.0, keys.number( "MaxNPCCount", 1.0 ) ) );
		b.set( "maker.alive", (uint32_t) std::max( 0.0, keys.number( "MaxLiveChildren", 5.0 ) ) );
		b.set( "maker.every", (float) std::max( 0.0, keys.number( "SpawnFrequency", 5.0 ) ) ); // (-1: one as soon as its live ones allow: the FGD's "when the last dies")
		b.set( "maker.on", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		static const char* const SIGHT[] = { "seen", "unseen", "any" }, *const CHOOSE[] = { "nearest", "farthest", "any" };
		b.set( "maker.places", keys.text( "DestinationGroup" ) ).set( "maker.hidden", ( flags & 128 ) != 0 );
		b.set( "maker.sight", limen::stl::string( SIGHT[std::clamp( (int) keys.number( "CriterionVisibility", 2.0 ), 0, 2 )] ) );
		b.set( "maker.choose", limen::stl::string( CHOOSE[std::clamp( (int) keys.number( "CriterionDistance", 2.0 ), 0, 2 )] ) );
		for ( auto& link : keys.outputs ) if ( limen::string::lowercase( link.relation ) == "onspawnnpc" ) link.relation = "OnEntitySpawned";
	}
	// a place an NPC maker makes at (monstermaker.cpp's CNPCSpawnDestination): ReuseDelay, RenameNPC, OnSpawnNPC as its OnEntitySpawned
	else if ( classname == "info_npc_spawn_destination" ) {
		b.behavior( "SpawnPlaceBehavior" );
		b.set( "spawnPlace.reuse", (float) keys.number( "ReuseDelay", 1.0 ) ).set( "spawnPlace.rename", keys.text( "RenameNPC" ) );
		for ( auto& link : keys.outputs ) if ( limen::string::lowercase( link.relation ) == "onspawnnpc" ) link.relation = "OnEntitySpawned";
	}
	else if ( classname == "point_template" ) {
		limen::stl::vector<limen::stl::string> originals;
		for ( int i = 1; i <= 16; ++i ) if ( const auto name = keys.text( FMT_FORMAT( "Template{:02}", i ) ); !name.empty() ) originals.emplace_back( name );
		b.set( "template.originals", originals );
		b.set( "template.keep", ( flags & 1 ) != 0 );
		b.set( "template.names", ( flags & 2 ) != 0 );
		b.behavior( "TemplateBehavior" );
	}
	// the sound of where the player is (soundscape.cpp): its soundscape of the games' scripts, its radius (-1 anywhere it sees), position0..7 the
	// entities its placed sounds are heard from, StartDisabled; a triggerable one as a plain one (its trigger_soundscape: not yet)
	else if ( classname == "env_soundscape" || classname == "env_soundscape_triggerable" ) {
		auto map = limen::string::lowercase( import.model ? import.model->uri : limen::stl::string() );
		map = map.substr( map.find_last_of( "/\\" ) == limen::stl::string::npos ? 0 : map.find_last_of( "/\\" ) + 1 );
		if ( map.ends_with( ".bsp" ) ) map.resize( map.size() - 4 );
		if ( !ext::valve::soundscape( keys.text( "soundscape" ), map, b ) ) LIMEN_MSG_WARNING( "{} {}: no soundscape {}", classname, keys.text( "targetname" ), keys.text( "soundscape" ) );
		limen::stl::vector<limen::stl::string> places;
		for ( int i = 0; i < 8; ++i ) places.emplace_back( keys.text( FMT_FORMAT( "position{}", i ) ) );
		while ( !places.empty() && places.back().empty() ) places.pop_back();
		b.set( "soundscape.places", places );
		const float radius = (float) keys.number( "radius", 128.0 );
		b.set( "soundscape.radius", radius < 0.0f ? -1.0f : radius * units );
		b.set( "soundscape.on", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.behavior( "SoundscapeBehavior" ); ext::valve::sounding( b );
	}
	// a rope from it to its NextKey's (rope.cpp, c_rope.cpp): none and not Dangling, nothing; Slack less Source's 100 more than they are apart (Type 0
	// ten nodes, 1 four, 2 two, none five), Subdiv points between, Width, RopeMaterial (none: cable/cable), a texel every TextureScale / 4 units
	// along, pulled by Source's rope gravity (1500 units/s^2); Dangling: its far end free
	else if ( classname == "keyframe_rope" || classname == "move_rope" ) {
		const auto next = keys.text( "NextKey" );
		const bool dangling = keys.number( "Dangling", 0.0 ) != 0.0;
		if ( !next.empty() || dangling ) {
			const float slack = ( (float) keys.number( "Slack", 25.0 ) - 100.0f ) * units;
			b.set( "rope.to", next );
			b.set( "rope.slack", slack );
			b.set( "rope.length", std::max( 0.0f, slack ) );
			const int type = keys.has( "Type" ) ? (int) keys.number( "Type", 0.0 ) : -1;
			b.set( "rope.nodes", (uint32_t) ( type == 0 ? 10 : type == 1 ? 4 : type == 2 ? 2 : 5 ) );
			int subdiv = (int) keys.number( "Subdiv", 2.0 );
			if ( subdiv == 255 ) subdiv = 2;
			b.set( "rope.between", (uint32_t) std::clamp( subdiv, 0, 7 ) );
			b.set( "rope.width", (float) keys.number( "Width", 2.0 ) * units );
			auto material = keys.text( "RopeMaterial" );
			if ( material.empty() ) { const int shader = (int) keys.number( "RopeShader", 0.0 ); material = shader == 1 ? "cable/rope" : shader == 2 ? "cable/chain" : "cable/cable"; }
			material = limen::string::lowercase( limen::string::replace( material, "\\", "/" ) );
			if ( !material.ends_with( ".vmt" ) ) material += ".vmt";
			if ( !material.starts_with( "materials/" ) ) material = "materials/" + material;
			b.set( "rope.image", "valve://" + material );
			b.set( "rope.texel", (float) keys.number( "TextureScale", 4.0 ) * units / 4.0f );
			b.set( "rope.gravity", pod::Vector3f{ 0.0f, -1500.0f * units, 0.0f } );
			b.set( "rope.loose", dangling );
			b.behavior( "RopeBehavior" );
		}
	}
	// the frame its target's or its material's textures show, by I/O (its textures: the importer's describeTextureFrames)
	else if ( classname == "env_texturetoggle" || classname == "material_modify_control" ) b.behavior( "TextureFrameBehavior" );
	// what is heard about its target (MaxRange units) heard again at its SpeakerName (env_microphone.cpp: Breen's broadcast relayed to the screens)
	else if ( classname == "env_microphone" ) {
		b.set( "microphone.target", keys.text( "target" ) );
		b.set( "microphone.speaker", keys.text( "SpeakerName" ) );
		b.set( "microphone.range", (float) keys.number( "MaxRange", 240.0 ) * units );
		b.set( "microphone.on", keys.number( "StartDisabled", 0.0 ) == 0.0 );
		b.behavior( "MicrophoneBehavior" );
	}
	// two kept from meeting while it is on (logic_collision_pair: StartDisabled 1, their collisions off as it starts; DisableCollisions and
	// EnableCollisions): a joint that holds nothing (a see-saw's seat turns through its stand)
	else if ( classname == "logic_collision_pair" ) {
		b.set( "joint.kind", "apart" );
		b.set( "joint.a", keys.text( "attach1" ) );
		b.set( "joint.b", keys.text( "attach2" ) );
		b.set( "joint.collide", false );
		b.set( "joint.on", keys.number( "startdisabled", 0.0 ) != 0.0 );
		b.behavior( "JointBehavior" );
	}
	// a template's entities made where it is (env_entity_maker.cpp), sent off at PostSpawnSpeed along PostSpawnDirection's angles
	else if ( classname == "env_entity_maker" ) {
		b.set( "maker.template", keys.text( "EntityTemplate" ) );
		if ( const float speed = (float) keys.number( "PostSpawnSpeed", 0.0 ); speed > 0.0f ) {
			const auto pyr = ::triple( keys, "PostSpawnDirection" );
			b.set( "maker.velocity", ::forward( pyr.x, pyr.y ) * ( speed * units ) );
			b.set( "maker.spread", (float) keys.number( "PostSpawnDirectionVariance", 0.15 ) );
		}
		b.behavior( "MakerBehavior" );
	}
	// two bodies jointed (physconstraint.cpp, phys_controller.cpp): attach1 and attach2 by name, none the world; forcelimit and torquelimit the weight,
	// lbs, and weight times reach, lbs in, that break it; flag 1 they no longer meet, 4 it starts off; its axes and ends are points of the map's
	else if ( classname.starts_with( "phys_" ) && describesClass( classname ) ) {
		constexpr float POUND = 0.45359237f, INCH = 0.0254f, GRAVITY = 9.81f;
		const auto origin = impl::convertPos( ::triple( keys, "origin" ) );
		const auto point = [&]( const char* key ) { return impl::convertPos( ::triple( keys, key ) ); };
		const auto axisTo = [&]( const char* key ) { const auto way = point( key ) - origin; return limen::vector::magnitude( way ) > 1.0e-8f ? limen::vector::normalize( way ) : pod::Vector3f{ 0, 1, 0 }; };
		const bool motor = classname == "phys_motor";
		b.set( "joint.a", keys.text( "attach1" ) );
		b.set( "joint.b", motor ? limen::stl::string() : keys.text( "attach2" ) );
		b.set( "joint.break.force", (float) keys.number( "forcelimit", 0.0 ) * POUND * GRAVITY );
		b.set( "joint.break.torque", (float) keys.number( "torquelimit", 0.0 ) * POUND * INCH * GRAVITY );
		::put( b, "joint.break.sound", ::sound( keys.text( "breaksound" ) ) );
		b.set( "joint.collide", motor || !( flags & 1 ) );
		b.set( "joint.on", motor ? ( flags & 1 ) != 0 : !( flags & 4 ) );
		if ( classname == "phys_ballsocket" ) b.set( "joint.kind", "ball" );
		else if ( classname == "phys_constraint" ) b.set( "joint.kind", "weld" );
		// its friction is the axis' by a thousand, kg in^2 / s^2 (vphysics)
		else if ( classname == "phys_hinge" ) {
			b.set( "joint.kind", "hinge" );
			b.set( "joint.axis", axisTo( "hingeaxis" ) );
			b.set( "joint.friction", (float) keys.number( "hingefriction", 0.0 ) * 1000.0f * INCH * INCH );
		}
		// flag 2: it slides between its place and its axis' end; its speed by I/O in units/s
		else if ( classname == "phys_slideconstraint" ) {
			b.set( "joint.kind", "slider" );
			b.set( "joint.axis", axisTo( "slideaxis" ) );
			if ( flags & 2 ) { b.set( "joint.min", 0.0f ); b.set( "joint.max", limen::vector::norm( point( "slideaxis" ) - origin ) ); }
			b.set( "joint.friction", (float) keys.number( "slidefriction", 0.0 ) * POUND * GRAVITY );
			b.set( "joint.units", units );
		}
		// as long as from its place to its attachpoint and its addlength more; flag 2 a rod
		else if ( classname == "phys_lengthconstraint" ) {
			b.set( "joint.kind", "length" );
			b.set( "joint.to", point( "attachpoint" ) );
			b.set( "joint.length", limen::vector::norm( point( "attachpoint" ) - origin ) + (float) keys.number( "addlength", 0.0 ) * units );
			b.set( "joint.rigid", ( flags & 2 ) != 0 );
		}
		// from its place to its springaxis, its length 0 as far as they are; its constant and damping per inch
		else if ( classname == "phys_spring" ) {
			b.set( "joint.kind", "spring" );
			b.set( "joint.to", point( "springaxis" ) );
			if ( keys.number( "length", 0.0 ) > 0.0 ) b.set( "joint.length", (float) keys.number( "length", 0.0 ) * units );
			b.set( "joint.stiffness", (float) keys.number( "constant", 50.0 ) / INCH );
			b.set( "joint.damping", (float) keys.number( "damping", 2.0 ) / INCH );
		}
		// its limits in degrees about Source's x, y and z, in the engine's axes (x = -y, y = z, z = x)
		else if ( classname == "phys_ragdollconstraint" ) {
			const auto limit = [&]( const char* key ) { return (float) keys.number( key, 0.0 ) * RAD; };
			b.set( "joint.kind", "ragdoll" );
			b.set( "joint.lower", pod::Vector3f{ -limit( "ymax" ), limit( "zmin" ), limit( "xmin" ) } );
			b.set( "joint.upper", pod::Vector3f{ -limit( "ymin" ), limit( "zmax" ), limit( "xmax" ) } );
		}
		// turns attach1 about its axis at its speed, degrees/s, reached in its spinup; flag 4 a hinge there too
		else if ( motor ) {
			b.set( "joint.kind", ( flags & 4 ) ? "hinge" : "motor" );
			b.set( "joint.axis", axisTo( "axis" ) );
			b.set( "joint.speed", (float) keys.number( "speed", 0.0 ) );
			b.set( "joint.spinup", (float) std::max( 0.0, keys.number( "spinup", 1.0 ) ) );
		}
		b.behavior( "JointBehavior" );
	}
	// set off by a look from within it at its target (triggers.cpp's CTriggerLook: FieldOfView a cosine, LookTime, timeout; flag 128 once)
	else if ( classname == "trigger_look" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
		b.set( "trigger.look.target", keys.text( "target" ) );
		b.set( "trigger.look.cone", (float) keys.number( "FieldOfView", 0.9 ) );
		b.set( "trigger.look.time", (float) keys.number( "LookTime", 0.5 ) );
		b.set( "trigger.look.timeout", (float) keys.number( "timeout", 0.0 ) );
		b.set( "trigger.once", ( flags & 128 ) != 0 );
		b.set( "trigger.wait", 0.0f );
	}
	else if ( classname == "trigger_multiple" || classname == "trigger_once" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		const float wait = (float) keys.number( "wait", 0.0 );
		if ( classname == "trigger_once" || wait < 0.0f ) b.set( "trigger.once", true );
		else b.set( "trigger.wait", wait == 0.0f ? 0.2f : wait );
	}
	// damage per second to what is in it, applied in halves, with its kind and cap
	else if ( classname == "trigger_hurt" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "hurt.damage", (float) keys.number( "damage", 10.0 ) );
		b.set( "hurt.cap", (float) keys.number( "damagecap", 20.0 ) );
		b.set( "hurt.kind", (uint32_t) keys.number( "damagetype", 0.0 ) );
		b.behavior( "HurtBehavior" );
	}
	// pushes along pushdir, world angles turned into its local space, at its speed; 0 is source's 100
	else if ( classname == "trigger_push" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		const auto pyr = ::triple( keys, "pushdir" );
		b.set( "push.direction", limen::quaternion::rotate( limen::quaternion::inverse( b.draft().transform.orientation ), ::forward( pyr.x, pyr.y ) ) );
		const double speed = keys.number( "speed", 100.0 );
		b.set( "push.speed", (float) ( speed == 0.0 ? 100.0 : speed ) * units );
		b.behavior( "PushBehavior" );
	}
	// moves to its target, keeping its offset from the landmark if any; flag 32 keeps its facing
	else if ( classname == "trigger_teleport" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "teleport.destination", keys.text( "target" ) );
		const auto landmark = keys.text( "landmark" );
		if ( !landmark.empty() ) b.set( "teleport.landmark", landmark );
		b.set( "teleport.orient", ( flags & 32 ) == 0 );
		b.behavior( "TeleportBehavior" );
	}
	// removes what its flags and filter let in, never the player
	else if ( classname == "trigger_remove" ) {
		::triggered( b, keys, flags, bounds, ::whoOf( flags, 0 ) );
		b.set( "remove.dynamic", false );
		b.behavior( "RemoveBehavior" );
	}
	// scales the entering player's gravity, kept after it leaves
	else if ( classname == "trigger_gravity" ) {
		::triggered( b, keys, flags, bounds, ::PLAYERS );
		b.set( "gravity.scale", (float) keys.number( "gravity", 1.0 ) );
		b.set( "gravity.keep", true );
		b.behavior( "GravityBehavior" );
	}
	// any other trigger: only its outputs, the player's if its flags set none, as source's own touch
	else if ( classname.starts_with( "trigger_" ) ) ::triggered( b, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	// passes by name, by class or by other filters, FilterType 1 for any; Negated is a number, hammer's words read as 0
	else if ( classname == "filter_activator_name" || classname == "filter_activator_class" || classname == "filter_multi" || classname == "filter_combineball_type" ) {
		limen::stl::vector<limen::stl::string> list;
		const auto add = [&]( const char* key ) { const auto v = keys.text( key ); if ( !v.empty() ) list.emplace_back( v ); };
		if ( classname == "filter_activator_name" ) { add( "filtername" ); if ( !list.empty() ) b.set( "filter.names", list ); }
		else if ( classname == "filter_activator_class" ) { add( "filterclass" ); if ( !list.empty() ) b.set( "filter.classes", list ); }
		// (a ball by its state, balltype: 3 one a launcher sent off, the energy balls' only, filters.cpp's CFilterCombineBall)
		else if ( classname == "filter_combineball_type" ) b.set( "filter.classes", limen::stl::vector<limen::stl::string>{ keys.number( "balltype", 0.0 ) == 3.0 ? "prop_energy_ball" : "prop_combine_ball" } );
		else {
			for ( int i = 1; i <= 5; ++i ) add( FMT_FORMAT( "Filter{:02}", i ).c_str() );
			if ( !list.empty() ) b.set( "filter.members", list );
			b.set( "filter.any", keys.number( "FilterType", 0.0 ) == 1.0 );
		}
		b.set( "filter.negate", keys.number( "Negated", 0.0 ) != 0.0 );
		b.behavior( "FilterBehavior" );
	}
	// a train on its track: `speed` initial, `startspeed` max else |speed| else 100, origin `height` over the track
	// faces a point `wheels` ahead; orientationtype 0 never turns once placed, 2 and 3 blend its tracks' directions, 3 eased; velocitytype blends speeds
	// flags 1 no pitch, 2 not driven: takes its tracks' speeds, 8 not solid, 16 never turned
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
		else ::moving( b, keys, bounds, import, node );
	}
	// follows its corners at its speed, 0 is source's 100; starts by itself when unnamed, else when told
	// its box's centre rides the corners, never turned; flag 8 not solid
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
		else ::moving( b, keys, bounds, import, node );
	}
	// a path node: `target` next and `altpath` alternate as links, and its speed
	// a track's flags: 1 disabled, the end of the line, 4 alternate is the way back, 8 a passing train takes the track speeds, 16 teleport, 0x8000 alternate taken;
	// orientationtype 2 uses its own angles. a corner's wait, below 0 until told; flags 1 waits until told, 2 teleport
	else if ( classname == "path_track" || classname == "path_corner" ) {
		b.set( "pathNode.speed", (float) std::abs( keys.number( "speed", 0.0 ) ) * units );
		const auto link = [&]( const char* relation, const limen::stl::string& target ) {
			if ( target.empty() ) return;
			limen::io::Link entry;
			entry.relation = relation;
			entry.target = target;
			if ( std::find( keys.links.begin(), keys.links.end(), entry ) == keys.links.end() ) keys.links.emplace_back( std::move( entry ) );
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
	// tools/toolstrigger with no other class: a trigger for its outputs, touched as its flags set, else by the player
	else if ( touched ) ::triggered( b, keys, flags, bounds, ::whoOf( flags, ::PLAYERS ) );
	if ( voiced ) ext::valve::sounding( b );
	return true;
}

void ext::valve::describeEntity( limen::graph::ImportContext& import, int32_t index, Entity& keys ) {
	const auto& nodes = import.model->nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() || keys.keys.empty() ) return;
	const auto& node = nodes[index];
	auto& b = limen::graph::builderOf( import, node );
	const auto classname = keys.text( "classname" );
	const int flags = (int) keys.number( "spawnflags", 0.0 );
	const bool sky = keys.skyboxed; // drawn by the 3d sky's camera

	// its name, which may be a number; its links, the classes' first then its outputs, each once; its id is its hammerid
	if ( const auto* name = keys.key( "targetname" ) ) b.set( "io.name", *name );
	if ( !keys.outputs.empty() ) {
		for ( const auto& link : keys.outputs ) if ( std::find( keys.links.begin(), keys.links.end(), link ) == keys.links.end() ) keys.links.emplace_back( link );
		b.set( "io.links", keys.links );
	}
	if ( keys.has( "hammerid" ) ) b.id( limen::description::Id::of( keys.text( "hammerid" ) ) );
	// one that tells as it is out of the world (a box Portal makes again): out past 16384 units from the origin, or faster than 2000 a second along an
	// axis (CBaseEntity::IsInWorld)
	if ( std::any_of( keys.links.begin(), keys.links.end(), []( const limen::io::Link& link ) { return limen::string::lowercase( link.relation ) == "onoutofworld"; } ) )
		b.set( "physics.limits", pod::Vector2f{ 16384.0f * impl::sourceToMeters, 2000.0f * impl::sourceToMeters } );

	// its prefab and model asset, once
	const auto fromAsset = [&]( const char* prefab, const limen::stl::string& asset ) {
		const auto& assets = b.draft().assets;
		if ( std::any_of( assets.begin(), assets.end(), [&]( const auto& a ) { return a.uri == asset; } ) ) return;
		b.prefab( prefab );
		b.asset( asset );
	};
	const auto model = keys.text( "model" );
	const bool dynamic = classname.starts_with( "prop_dynamic" ) && model.ends_with( ".mdl" );
	// Source lights a model by where it is whatever moves it: an elevator's cabin (a prop_dynamic a func_tracktrain carries, with a static body) kept
	// the light of the dark room it started in all the way up its bright shaft
	if ( model.ends_with( ".mdl" ) && classname != "prop_static" ) b.set( "ambient.follow", true );
	bool ownModel = false;
	// a dynamic prop the map plays clips on (its DefaultAnim, what SetAnimation and SetDefaultAnimation ask) or shows other skins of (what Skin asks):
	// the engine's AnimatedBehavior; one with clips its model imported on its own, skinned, with its body, skin and the skins it shows by turns
	if ( dynamic ) {
		const auto clips = ext::valve::clipsOf( keys );
		const auto skins = ext::valve::skinsOf( keys );
		const int32_t body = (int32_t) keys.number( "body", keys.number( "SetBodyGroup", 0.0 ) ), skin = skins.front();
		ownModel = !clips.empty();
		if ( !clips.empty() ) {
			fromAsset( "ent://animated.json", "valve://" + model );
			// keyed by what shapes its model: props alike share one
			limen::stl::string shapes = ext::valve::mdlVariant( model, body, skin );
			for ( const auto& clip : clips ) shapes += "#" + clip;
			for ( size_t i = 1; i < skins.size(); ++i ) shapes += FMT_FORMAT( "#skin{}", skins[i] );
			b.set( "graph.key", shapes );
			if ( !keys.text( "DefaultAnim" ).empty() ) b.set( "graph.animations.animation", keys.text( "DefaultAnim" ) );
			b.set( "graph.valve.sequences", clips );
			// the sounds its clips play as they come to them (its sequences' AE_CL_PLAYSOUND and AE_CL_STOPSOUND: an elevator's doors, a dropper's cover)
			limen::stl::vector<ext::valve::Sequence> sequences;
			limen::stl::vector<limen::AnimatedBehavior::Sound> sounds;
			if ( ext::valve::mdlSequences( "valve://" + model, sequences ) ) for ( const auto& sequence : sequences ) {
				if ( std::none_of( clips.begin(), clips.end(), [&]( const auto& clip ) { return limen::string::lowercase( clip ) == limen::string::lowercase( sequence.name ); } ) ) continue;
				for ( const auto& sound : sequence.sounds ) sounds.emplace_back( limen::AnimatedBehavior::Sound{ sequence.name, "script:" + sound.name, sound.seconds, sound.stop } );
			}
			if ( !sounds.empty() ) b.set( "animated.sounds", sounds );
			b.set( "graph.valve.body", body );
			b.set( "graph.valve.skin", skin );
			if ( skins.size() > 1 ) b.set( "graph.valve.skins", limen::stl::vector<int32_t>( skins.begin() + 1, skins.end() ) );
		}
		if ( !clips.empty() || skins.size() > 1 ) {
			// its skins by index: the mesh of each it shows (its model's variant), none for the rest
			limen::stl::vector<limen::stl::string> meshes;
			for ( const int32_t each : skins ) {
				if ( (int32_t) meshes.size() <= each ) meshes.resize( each + 1 );
				meshes[each] = ext::valve::mdlVariant( model, body, each );
			}
			b.set( "animated.animation", keys.text( "DefaultAnim" ) );
			b.set( "animated.skins", meshes );
			b.set( "animated.skin", skin );
			b.behavior( "AnimatedBehavior" );
		}
	}
	// a dynamic prop's body as Source's (CDynamicProp::CreateVPhysics): none where it is not solid (`solid` 0) or its model has no .phy (Portal's
	// doors are their brushes'); else its bone followers' (each bone's solid moved by its animation, the box dropper's cover and arms); else its one
	// solid where it is, which its animation moves none of (the elevator's doors); a box (`solid` 2) of its model's bounds. Never held
	const int solid = dynamic || classname == "prop_static" ? (int) keys.number( "solid", 6.0 ) : 0;
	if ( dynamic && ownModel ) {
		const auto file = "valve://" + model;
		const auto followers = solid == 6 && keys.number( "DisableBoneFollowers", 0.0 ) == 0.0 ? ext::valve::mdlFollowers( file ) : limen::stl::vector<limen::stl::string>{};
		const int32_t solids = solid == 6 ? ext::valve::phySolids( file ) : 0;
		if ( !followers.empty() && solids > 0 ) b.set( "graph.followers", followers );
		else if ( solids == 1 || solid == 2 ) {
			b.set( "physics.type", solid == 2 ? "obb" : "hull" );
			b.set( "physics.mass", 0.0f );
			b.set( "physics.category", "static" );
		}
		keys.bodied = keys.holdable = true;
		b.set( "holdable", false );
	}
	// (a static prop not solid, `solid` 0 in its lump: what Source's walkers and the player pass through, a queue's rails kept by clip brushes)
	else if ( ( dynamic || classname == "prop_static" ) && 0 <= node.mesh && node.mesh < (int32_t) import.model->meshes.size() && ( solid == 0 || ( dynamic && solid == 6 && limen::graph::colliderOf( *import.model, import.model->meshes[node.mesh] ).empty() ) ) ) {
		b.set( "physics.type", "none" );
		keys.bodied = keys.holdable = true;
		b.set( "holdable", false );
	}
	// a prop's body: its collision model, else a box, about its centre of mass, with its model's mass
	// only prop_physics and func_physbox move, unless motion is off or in the sky; holdable if it moves, is light and its flags allow; doors never
	else if ( ( classname.starts_with( "prop_" ) || classname == "func_physbox" ) && 0 <= node.mesh && node.mesh < (int32_t) import.model->meshes.size() ) {
		const auto& meshName = import.model->meshes[node.mesh];
		const bool motionDisabled = ( flags & 8 ) != 0, preventPickup = ( flags & 512 ) != 0;
		const auto& model = keys.model;
		float baseMass = model.read ? model.mass : 1.0f, damping = model.damping, rotdamping = model.rotdamping;
		// its solid's own over its model's (overridescript: "key,value,..."; physics.cpp's PhysParseSurfaceData over the .phy's): mass, damping, rotdamping
		{
			const auto parts = limen::string::split( keys.text( "overridescript" ), "," );
			for ( size_t i = 0; i + 1 < parts.size(); i += 2 ) {
				const auto key = limen::string::lowercase( limen::string::trim( parts[i] ) );
				const float value = (float) std::atof( limen::string::trim( parts[i + 1] ).c_str() );
				if ( key == "mass" && value > 0.0f ) baseMass = value;
				else if ( key == "damping" ) damping = value;
				else if ( key == "rotdamping" ) rotdamping = value;
			}
		}
		float massScale = (float) keys.number( "massScale", 1.0 );
		if ( !( massScale > 0.0f ) ) massScale = 1.0f; // (props.cpp scales only by one above 0: cs_office's props say 0)
		if ( !( classname.starts_with( "prop_physics" ) || classname == "func_physbox" ) || sky ) massScale = 0;
		const float mass = baseMass * massScale;
		b.set( "physics.type", massScale ? "obb" : "mesh" );
		b.set( "physics.mass", mass );
		// (a still one of a grate's model, its QC's $contents "grate" (CONTENTS_GRATE, not solid: escape_00's chain-link fences): solid to what is
		// solid, shots, sight and a portal's shot through)
		const bool grate = model.read && ( model.contents & 0x8 ) && !( model.contents & 0x1 );
		b.set( "physics.category", massScale ? "dynamic" : grate ? "grate" : "static" );
		if ( motionDisabled && mass > 0.0f ) b.set( "physics.still", true ); // until EnableMotion
		// (its drag, per second, as vphysics': a swing's seat, rotdamping 3.5, comes to rest)
		if ( mass > 0.0f && damping > 0.0f ) b.set( "physics.linearDamping", damping );
		if ( mass > 0.0f && rotdamping > 0.0f ) b.set( "physics.angularDamping", rotdamping );
		if ( !limen::graph::colliderOf( *import.model, meshName ).empty() ) {
			b.set( "physics.type", "hull" );
			if ( model.centered ) { b.set( "physics.center", model.center ); b.set( "physics.offset", model.center ); }
		}
		// Start Asleep (a prop's flag 1, a physbox's 4096): where it was put until something touches it, a painting on a wall (cs_office's)
		if ( mass > 0.0f && ( classname == "func_physbox" ? ( flags & 4096 ) : ( flags & 1 ) ) ) b.set( "physics.asleep", true );
		keys.bodied = true;
		// (what the player lifts: Half-Life 2's 35 kg, Portal's 85: its cube is 40)
		const float lift = ext::valve::portal::game( import ) ? ext::valve::portal::LIFT_MASS : 35.0f;
		if ( !keys.holdable ) { b.set( "holdable", mass > 0.0f && mass <= lift && !preventPickup ); keys.holdable = true; } // a still prop's mass is 0 (one held still is not held while it is)
		// carried at its model's angles to the player's facing (CPhysicsProp's preferred_carryangles: a car battery's), as an entity's angles turn
		if ( model.read && !limen::property::isUnset( model.carryAngles.x ) ) b.set( "carried.turn", limen::quaternion::euler( model.carryAngles.x * RAD, -model.carryAngles.y * RAD, -model.carryAngles.z * RAD ) );
	}
	// a weapon or an item: an item of the inventory's, a body that moves, its model's mass (ext::valve::describeItem)
	else if ( ( ext::valve::describesItem( classname ) || classname == "item_item_crate" ) && 0 <= node.mesh && node.mesh < (int32_t) import.model->meshes.size() ) {
		const auto& model = keys.model;
		b.set( "physics.type", limen::graph::colliderOf( *import.model, import.model->meshes[node.mesh] ).empty() ? "obb" : "hull" );
		if ( model.centered ) { b.set( "physics.center", model.center ); b.set( "physics.offset", model.center ); }
		b.set( "physics.mass", model.read && model.mass > 0.0f ? model.mass : 1.0f );
		b.set( "physics.category", "dynamic" );
		// (flag 1, Start Constrained: held where it is, by its parent as that moves, until taken: Portal's gun on its turning pedestal)
		if ( classname != "item_item_crate" && ( flags & 1 ) ) b.set( "physics.still", true );
		keys.bodied = keys.holdable = true;
		if ( classname == "item_item_crate" ) ext::valve::describeCrate( b, keys.text( "ItemClass" ), (uint32_t) std::max( 1.0, keys.number( "ItemCount", 1.0 ) ) );
		else {
			ext::valve::describeItem( b, classname );
			if ( classname == "weapon_portalgun" ) ext::valve::portal::describeGun( b, &keys ); // (Portal's own over it)
		}
	}
	// a wall charger: still, its model's body (ext::valve::describeCharger)
	else if ( ext::valve::describesCharger( classname ) && node.mesh >= 0 ) {
		b.set( "physics.type", limen::graph::colliderOf( *import.model, import.model->meshes[node.mesh] ).empty() ? "mesh" : "hull" );
		b.set( "physics.mass", 0.0f );
		b.set( "physics.category", "static" );
		keys.bodied = true;
		ext::valve::describeCharger( b, classname, flags );
	}
	// what the player needs, chosen as it starts (ext::valve::resupplyFor)
	// (a master, flag 2, only holds what others are to give: it makes nothing)
	else if ( classname == "item_dynamic_resupply" ) { if ( !( flags & 2 ) ) b.behavior( "ResupplyBehavior" ); }
	// one of the game's four characters
	else if ( classname == "hostage_entity" ) fromAsset( "ent://hostage.json", FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + index % 4 ) );
	// a ladder: a climbed volume, its medium from its brush, no body
	else if ( classname == "func_ladder" ) {}
	// every other func_ brush is solid like the world: func_wall, func_breakable_surf, func_lod unless Solid is off
	// except the volumes passed through: zones, clips for what is not the player, effects drawn in a volume
	else if ( classname.starts_with( "func_" ) && !keys.bodied ) {
		static const char* volumes[] = {
			"func_illusionary", "func_areaportal", "func_areaportalwindow", "func_occluder", "func_precipitation", "func_dustmotes",
			"func_dustcloud", "func_smokevolume", "func_clip_vphysics", "func_vehicleclip", "func_buyzone", "func_bomb_target",
			"func_hostage_rescue", "func_no_defuse", "func_water_analog", "func_respawnroom", "func_regenerate", "func_capturezone",
		};
		const bool volume = classname.starts_with( "func_nav_" ) || std::any_of( std::begin( volumes ), std::end( volumes ), [&]( const char* name ){ return classname == name; } )
			|| ( classname == "func_lod" && keys.number( "Solid", 0.0 ) != 0.0 );
		b.set( "physics.type", "mesh" );
		b.set( "physics.category", volume ? "trigger" : keys.clip ? "clip" : "static" );
		if ( keys.clip && !volume ) b.set( "physics.mask", "clip" );
		if ( classname == "func_breakable_surf" ) b.set( "physics.see through", true ); // (a pane of glass: NPCs see through it)
		keys.bodied = true;
	}

	if ( sky && node.mesh >= 0 ) b.set( "sky", true );
	// a static prop never moves: the GI's static world, not voxelized each frame with what moves
	else if ( classname == "prop_static" && node.mesh >= 0 ) b.set( "gi.static", true );
	// marked to cast no shadow (a static prop's lump flag, an entity's key): VRAD skips it, and a lamp's fixture about its bulb stays out of its map
	if ( node.mesh >= 0 && keys.number( "disableshadows", 0.0 ) != 0.0 ) b.set( "shadow.none", true );
	// a camera whose feed monitors show (point_camera.cpp: on unless flag 1, into _rt_Camera, `FOV` degrees, 256 by 256 as Source's camera texture)
	if ( classname == "point_camera" ) {
		b.set( "feed.texture", limen::stl::string( "_rt_camera" ) );
		b.set( "feed.fov", (float) keys.number( "FOV", 90.0 ) );
		b.set( "feed.size", pod::Vector2ui{ 256, 256 } );
		b.set( "feed.on", ( flags & 1 ) == 0 );
		b.behavior( "FeedBehavior" );
	}
	// the 3d sky's camera: the sky is seen from it, the world placed over its scale
	if ( classname == "sky_camera" ) {
		b.set( "skyCamera.scale", (float) keys.number( "scale", 16.0 ) );
		b.behavior( "SkyCameraBehavior" );
	}

	// a spot's cone: `_cone` degrees, full within `_inner_cone`, `_exponent` between; hammer defaults 45, 30, 1
	// a sun: the map's first light_environment with its `_light` colour and brightness, later ones dark; SunSpreadAngle
	// both face their angles, `pitch` negated, unless parented
	if ( classname == "light_spot" || classname == "light_environment" ) {
		if ( classname == "light_spot" ) {
			const auto degrees = []( float angle ) { return std::round( angle * 1000.0f ) / 1000.0f; };
			const float outer = degrees( (float) keys.number( "_cone", 45.0 ) );
			const float inner = std::min( degrees( (float) keys.number( "_inner_cone", 30.0 ) ), outer );
			b.set( "light.type", limen::LightBehavior::SPOT );
			b.set( "light.cone.outer", outer );
			b.set( "light.cone.inner", inner );
			b.set( "light.cone.exponent", (float) keys.number( "_exponent", 1.0 ) );
			// and its light goes as the cosine of its angle from its axis throughout, as VRAD lit the map by it and Source lights models by it
			b.set( "light.cone.cosine", true );
		} else {
			int32_t first = -1;
			for ( size_t i = 0; first < 0 && i < nodes.size(); ++i ) if ( limen::graph::nameOf( import, (int32_t) i ) == "light_environment" ) first = (int32_t) i;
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
			b.set( "light.type", limen::LightBehavior::DIRECTIONAL );
			b.set( "light.color", pod::Vector3f{ std::pow( rgba[0] / 255.0f, 2.2f ), std::pow( rgba[1] / 255.0f, 2.2f ), std::pow( rgba[2] / 255.0f, 2.2f ) } );
			b.set( "light.power", index == first ? rgba[3] / 255.0f : 0.0f );
			b.set( "light.spread", (float) keys.number( "SunSpreadAngle", 0.0 ) );
			// its `_ambient`, the sky's light, as the map's `sky.ambient` (limen::graph::Scenery), as its `_light` is read
			if ( index == first && keys.has( "_ambient" ) ) {
				float ambient[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
				const auto text = keys.text( "_ambient" );
				const char* from = text.c_str();
				for ( size_t i = 0; i < 4 && *from; ++i ) {
					char* end = nullptr;
					const float value = std::strtof( from, &end );
					if ( end == from ) break;
					ambient[i] = value;
					from = end;
				}
				const float power = ambient[3] / 255.0f;
				limen::graph::builderOf( import ).set( "sky.ambient", pod::Vector3f{ std::pow( ambient[0] / 255.0f, 2.2f ) * power, std::pow( ambient[1] / 255.0f, 2.2f ) * power, std::pow( ambient[2] / 255.0f, 2.2f ) * power } );
			}
		}
		if ( !keys.text( "parentname" ).empty() ) return;
		pod::Vector3f angles = ::triple( keys, "angles" );
		if ( keys.has( "pitch" ) ) angles.x = -(float) keys.number( "pitch", 0.0 );
		const float pitch = angles.x * RAD, yaw = angles.y * RAD;
		const pod::Vector3f source = { std::cos( pitch ) * std::cos( yaw ), std::cos( pitch ) * std::sin( yaw ), -std::sin( pitch ) };
		const pod::Vector3f direction = { -source.y, source.z, source.x };
		const pod::Vector3f forward = { 0, 0, 1 };
		const float cosine = limen::vector::dot( forward, direction );
		if ( cosine > 0.99999f ) b.orientation( limen::quaternion::identity() );
		else if ( cosine < -0.99999f ) b.orientation( limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 3.14159265358979f ) );
		else b.orientation( limen::quaternion::axisAngle( limen::vector::normalize( limen::vector::cross( forward, direction ) ), std::acos( cosine ) ) );
	}
}
#endif

void ext::valve::gatherTemplates( limen::graph::ImportContext& import, limen::stl::vector<Entity>& entities ) {
	auto& nodes = import.model->nodes;
	const size_t count = std::min( entities.size(), nodes.size() );
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<size_t>> named;
	for ( size_t i = 0; i < count; ++i ) if ( const auto* name = entities[i].key( "targetname" ) ) named[limen::string::lowercase( *name )].emplace_back( i );
	// where each is in the map: about its parent where parentEntities put it under one (about where the map put the parent, if elsewhere)
	limen::stl::unordered_map<int32_t, int32_t> above;
	for ( size_t i = 0; i < nodes.size(); ++i ) for ( const auto child : nodes[i].children ) above[child] = (int32_t) i;
	const std::function<pod::Transform<>( int32_t )> worldOf = [&]( int32_t node ) {
		auto world = limen::graph::localOf( import, node );
		const auto up = above.find( node );
		if ( up == above.end() ) return world;
		const int32_t p = up->second;
		const auto base = p < (int32_t) entities.size() && entities[p].placed ? *entities[p].placed : worldOf( p );
		world.position = limen::transform::apply( base, world.position );
		world.orientation = limen::quaternion::multiply( base.orientation, world.orientation );
		return world;
	};
	for ( size_t t = 0; t < count; ++t ) {
		const auto maker = entities[t].text( "classname" );
		if ( maker != "point_template" && maker != "npc_template_maker" ) continue;
		const auto template_ = worldOf( (int32_t) t );
		limen::stl::vector<ext::json::Value> made;
		limen::stl::vector<limen::stl::string> parents;
		// (a point_template's entities by Template01..16; an NPC maker's its TemplateName)
		limen::stl::vector<limen::stl::string> names;
		if ( maker == "npc_template_maker" ) names.emplace_back( entities[t].text( "TemplateName" ) );
		else for ( int i = 1; i <= 16; ++i ) names.emplace_back( entities[t].text( FMT_FORMAT( "Template{:02}", i ) ) );
		for ( const auto& name : names ) {
			if ( name.empty() ) continue;
			const auto found = named.find( limen::string::lowercase( name ) );
			if ( found == named.end() ) { LIMEN_MSG_WARNING( "{} {}: no {}", maker, entities[t].text( "targetname" ), name ); continue; }
			for ( const size_t m : found->second ) {
				auto& keys = entities[m];
				const auto model = keys.text( "model" );
				limen::description::Description copy = limen::graph::builderOf( import, nodes[m] ).draft();
				copy.id = {}; copy.parent = {}; copy.deltas.clear(); copy.entities.clear(); // (its maker's to give)
				// placed about the template, under its parent as it is made (Source's SpawnHierarchicalList); an NPC maker's at the maker, turned as
				// it is (CTemplateNPCMaker::MakeNPC)
				copy.transform = maker == "npc_template_maker" ? pod::Transform<>{} : limen::transform::relative( template_, worldOf( (int32_t) m ) );
				copy.transformSet = limen::description::Description::POSITION | limen::description::Description::ORIENTATION;
				const auto parent = keys.text( "parentname" );
				parents.emplace_back( parent.substr( 0, parent.find( ',' ) ) );
				// a model's prop: its model a graph of its own (the map's mesh of it is the map's)
				if ( model.ends_with( ".mdl" ) && !copy.graphed() ) {
					const int32_t body = (int32_t) keys.number( "body", keys.number( "SetBodyGroup", 0.0 ) ), skin = (int32_t) keys.number( "skin", 0.0 );
					limen::description::Builder own;
					own.prefab( "ent://model.json" ).asset( "valve://" + model );
					own.set( "graph.key", ext::valve::mdlVariant( model, body, skin ) );
					own.set( "graph.valve.body", body );
					own.set( "graph.valve.skin", skin );
					own.set( "graph.baking.enabled", false );
					// its body a box fitted to its model as it comes in (a hull or mesh body is its map node's: the map's own mesh of it), as an item's
					uint8_t shape = 0;
					if ( limen::description::read( { &copy }, "physics.type", shape ) && ( shape == limen::ObjectBehavior::HULL || shape == limen::ObjectBehavior::MESH ) ) {
						own.set( "physics.type", "bounding box" );
						own.set( "physics.center", pod::Vector3f{ NAN, NAN, NAN } ).set( "physics.extent", pod::Vector3f{ NAN, NAN, NAN } ).set( "physics.offset", pod::Vector3f{} );
					}
					limen::description::overlay( copy, own.build() );
				}
				// a brush entity that is drawn (a trigger never is): its brush model a graph of its own, read from the map; its body from that
				else if ( model.starts_with( "*" ) && !keys.text( "classname" ).starts_with( "trigger_" ) && nodes[m].mesh >= 0 && !copy.graphed() ) {
					const int32_t brush = std::atoi( model.c_str() + 1 );
					limen::description::Builder own;
					own.prefab( "ent://model.json" ).asset( import.model->uri );
					own.set( "graph.key", FMT_FORMAT( "{}#brush{}", import.model->uri, brush ) );
					own.set( "graph.valve.brush", brush );
					own.set( "graph.baking.enabled", false );
					limen::description::overlay( copy, own.build() );
				}
				made.emplace_back( limen::description::toJson( copy ) );
			}
		}
		limen::graph::builderOf( import, nodes[t] ).set( "template.entities", made ).set( "template.parents", parents );
	}
}
