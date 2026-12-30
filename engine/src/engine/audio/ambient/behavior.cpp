#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AmbientSoundBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AmbientSoundBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AmbientSoundBehavior::State;
	using Loop = limen::AmbientSoundBehavior::Loop;
	using Kind = limen::io::Kind;
	constexpr float STEP = 0.1f; // fade step, seconds

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// the entity it plays on now: the one named `from`, else itself
	limen::Object& voiceOf( limen::Object& self, const State& m ) {
		auto* state = m.from.empty() ? nullptr : limen::io::stateOf( self );
		if ( !state ) return self;
		const auto found = limen::io::find( *state, m.from, "" );
		return found.empty() || !found.front() ? self : found.front()->as<limen::Object>();
	}
	// the entity what plays plays on (itself, where that one is gone)
	limen::Object& playing( limen::Object& self, const State& m ) {
		auto* on = m.run.voice ? limen::Entity::find( m.run.voice ) : nullptr;
		return on ? on->as<limen::Object>() : self;
	}
	// applies the current volume and pitch
	void adjusted( limen::Object& self, State& m ) { limen::sound::adjust( ::playing( self, m ), m.run.file, std::max( 0.0f, m.run.volume ) * m.run.gain, m.run.pitch ); }
	// its sound from the start, stopping what played before
	void start( limen::Object& self, State& m ) {
		limen::sound::Resolved resolved;
		if ( !m.run.file.empty() ) { limen::sound::stop( ::playing( self, m ), m.run.file ); m.run.file.clear(); }
		if ( !limen::sound::resolve( m.sound, &self, resolved ) ) return;
		const bool loop = m.loop == Loop::YES || ( m.loop == Loop::AUTO && resolved.loop > 0 );
		const bool fileLoops = m.loop == Loop::AUTO && resolved.loop < 0;
		auto& voice = ::voiceOf( self, m );
		m.run.voice = &voice == &self ? 0 : voice.uid();
		m.run.file = limen::sound::play( voice, resolved, { .loop = loop, .spatial = m.spatial, .unique = true, .fileLoops = fileLoops,
			.volume = std::max( 0.0f, m.run.volume ) * m.run.gain, .pitch = m.run.pitch, .radius = m.radius > 0.0f ? m.radius : NAN, .reference = m.reference > 0.0f ? m.reference : NAN } );
	}
	void silence( limen::Object& self, State& m ) {
		limen::sound::stop( ::playing( self, m ), m.run.file );
		m.run.file.clear();
	}
	// a fade between two gains over a duration, a step each tenth of a second; steps of an earlier fade are dropped
	void step( limen::Object& self, State& m ) {
		limen::io::Message message;
		message.input = "Ramp";
		message.parameter = limen::io::Parameter::of( (int32_t) m.run.generation );
		message.caller = self.uid();
		limen::io::input( self, message, STEP );
	}
	void ramp( limen::Object& self, State& m, float from, float to, float seconds ) {
		++m.run.generation;
		m.run.from = from; m.run.to = to;
		m.run.faded = ::now( self ); m.run.fading = seconds;
		m.run.gain = seconds > 0.0f ? from : to;
		::adjusted( self, m );
		if ( seconds > 0.0f ) ::step( self, m );
		else if ( to <= 0.0f ) ::silence( self, m );
	}
	void ramped( limen::Object& self, State& m ) {
		if ( m.run.fading <= 0.0f ) return;
		const float t = std::min( 1.0f, (float) ( ::now( self ) - m.run.faded ) / m.run.fading );
		m.run.gain = m.run.from + ( m.run.to - m.run.from ) * t;
		::adjusted( self, m );
		if ( t < 1.0f ) { ::step( self, m ); return; }
		m.run.fading = 0.0f;
		if ( m.run.to <= 0.0f ) ::silence( self, m ); // faded out: stop
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( property.name == "ambientSound.volume" ) { m.run.volume = m.volume; ::adjusted( self, m ); }
		if ( property.name == "ambientSound.pitch" ) { m.run.pitch = m.pitch; ::adjusted( self, m ); }
		if ( property.name == "ambientSound.on" ) limen::AmbientSoundBehavior::set( self, m.on );
		if ( property.name == "ambientSound.sound" && m.run.on ) ::start( self, m );
	}
	static limen::init::Registration ambientSoundProperties( []{ limen::property::bind<limen::AmbientSoundBehavior::State>( ::changed ); } );
}

bool limen::AmbientSoundBehavior::loops( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.loop != Loop::AUTO ) return m.loop == Loop::YES;
	limen::sound::Resolved resolved;
	return !limen::sound::resolve( m.sound, &self, resolved ) || resolved.loop != 0; // per its file; unresolved counts as looping, Source's on-off sound
}
void limen::AmbientSoundBehavior::play( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( loops( self ) ) {
		if ( m.run.on && !m.run.file.empty() && m.run.to > 0.0f ) return; // already sounding
		m.run.on = true;
	}
	const bool fading = m.fade.x > 0.0f;
	m.run.gain = fading ? 0.0f : 1.0f;
	m.run.fading = 0.0f; ++m.run.generation;
	m.run.to = 1.0f;
	::start( self, m );
	if ( fading ) ::ramp( self, m, 0.0f, 1.0f, m.fade.x );
}
void limen::AmbientSoundBehavior::stop( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	m.run.on = false;
	if ( m.run.file.empty() ) return;
	if ( m.fade.y > 0.0f ) ::ramp( self, m, m.run.gain, 0.0f, m.fade.y * m.run.gain );
	else { ++m.run.generation; m.run.fading = 0.0f; ::silence( self, m ); }
}
void limen::AmbientSoundBehavior::set( limen::Object& self, bool on ) {
	if ( !loops( self ) ) return;
	if ( on ) play( self ); else stop( self );
}

void limen::AmbientSoundBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.run.on = m.on; m.run.volume = m.volume; m.run.pitch = m.pitch;
	m.run.began = { m.on, m.volume, m.pitch };
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "PlaySound", Kind::NONE, "it plays (one that loops: unless it does; one that does not: again)", []( limen::Entity& e, const limen::io::Message& ) { play( e.as<limen::Object>() ); } );
	in( "StopSound", Kind::NONE, "it stops", []( limen::Entity& e, const limen::io::Message& ) { stop( e.as<limen::Object>() ); } );
	in( "ToggleSound", Kind::NONE, "it stops if it loops and plays, else it plays", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& self = e.as<limen::Object>();
		if ( loops( self ) && meta( e ).run.on ) stop( self ); else play( self );
	} );
	in( "Volume", Kind::FLOAT, "how loud (times its volume units)", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); m.run.volume = std::max( 0.0f, msg.parameter.number * m.volumeUnits ); ::adjusted( e.as<limen::Object>(), m ); } );
	in( "Pitch", Kind::FLOAT, "how high (times its pitch units)", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); m.run.pitch = std::max( 0.01f, msg.parameter.number * m.pitchUnits ); ::adjusted( e.as<limen::Object>(), m ); } );
	in( "FadeIn", Kind::FLOAT, "it plays from silent to its volume over these seconds", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& self = e.as<limen::Object>();
		auto& m = meta( e );
		if ( m.run.file.empty() || ( loops( self ) && !m.run.on ) ) { const auto had = m.fade.x; m.fade.x = 0.0f; play( self ); m.fade.x = had; }
		::ramp( self, m, 0.0f, 1.0f, std::max( 0.0f, msg.parameter.number ) );
	} );
	in( "FadeOut", Kind::FLOAT, "it goes silent over these seconds, and stops", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& self = e.as<limen::Object>();
		auto& m = meta( e );
		m.run.on = false;
		if ( !m.run.file.empty() ) ::ramp( self, m, m.run.gain, 0.0f, std::max( 0.0f, msg.parameter.number ) );
	} );
	in( "Ramp", Kind::INT, "(its fade's next step)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller != e.uid() || (uint32_t) msg.parameter.integer != m.run.generation ) return;
		::ramped( e.as<limen::Object>(), m );
	} );
	// dark's link signals
	if ( limen::description::sets( self, "io.signals" ) ) {
		in( "TurnOn", Kind::NONE, "as PlaySound", []( limen::Entity& e, const limen::io::Message& ) { play( e.as<limen::Object>() ); } );
		in( "TurnOff", Kind::NONE, "as StopSound", []( limen::Entity& e, const limen::io::Message& ) { stop( e.as<limen::Object>() ); } );
	}
	// starts once the scene is spawned, its emitter too, unless its record restored it
	limen::io::atStart( self, []( limen::Entity& e ) { auto& m = e.getComponent<State>(); if ( m.run.on && !m.run.restored && m.run.file.empty() ) play( e.as<limen::Object>() ); } );
}
void limen::AmbientSoundBehavior::tick( limen::Object& self ) {}
void limen::AmbientSoundBehavior::render( limen::Object& self ) {}
void limen::AmbientSoundBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::AmbientSoundBehavior::State::properties() {
	using Self = limen::AmbientSoundBehavior::State;
	static const auto table = limen::property::table<Self>( "ambientSound", {
		LIMEN_PROPERTY( sound, "ambientSound.sound", "sound (file, script:, schema:, tags:)" ).file(),
		LIMEN_PROPERTY( on, "ambientSound.on", "playing at start" ),
		LIMEN_PROPERTY( loop, "ambientSound.loop", "loop; auto = as the file or schema says" ).named( { { "auto", 0 }, { "yes", 1 }, { "no", 2 } } ),
		LIMEN_PROPERTY( spatial, "ambientSound.spatial", "positional (else everywhere)" ),
		LIMEN_PROPERTY( volume, "ambientSound.volume", "volume" ).min( 0 ),
		LIMEN_PROPERTY( radius, "ambientSound.radius", "audible radius, metres; 0 = the sound's" ).min( 0 ),
		LIMEN_PROPERTY( reference, "ambientSound.reference", "heard whole this far, metres, then falling as one over the distance; 0 = the sound's" ).min( 0 ),
		LIMEN_PROPERTY( pitch, "ambientSound.pitch", "pitch; 1 = unchanged" ).min( 0.01 ),
		LIMEN_PROPERTY( fade, "ambientSound.fade", "fade in/out, seconds" ),
		LIMEN_PROPERTY( volumeUnits, "ambientSound.volumeUnits", "volume per unit of Volume" ).min( 0 ),
		LIMEN_PROPERTY( pitchUnits, "ambientSound.pitchUnits", "pitch per unit of Pitch" ).min( 0 ),
		LIMEN_PROPERTY( from, "ambientSound.from", "the entity it sounds from, by its I/O name: played on it, going where it goes; none: itself" ),
	} );
	return table;
}
// a record keeps nothing while unchanged; else on, replayed from the start on restore, volume and pitch
void limen::AmbientSoundBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.on == run.began.on && run.volume == run.began.volume && run.pitch == run.began.pitch ) return;
	writer.u8( 1 );
	writer.u8( run.on );
	writer.f32( run.volume );
	writer.f32( run.pitch );
}
void limen::AmbientSoundBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool sounding = reader.u8() != 0;
	const float loud = reader.f32(), high = reader.f32();
	if ( !reader.ok() ) return;
	run.volume = loud; run.pitch = high;
	run.restored = true;
	if ( sounding ) limen::AmbientSoundBehavior::play( self ); else limen::AmbientSoundBehavior::stop( self );
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h: its settings, whether it sounds, and what plays
LIMEN_LUA_NATIVE( limen::AmbientSoundBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::AmbientSoundBehavior::State)
namespace {
	namespace binds {
		bool sounding( const limen::AmbientSoundBehavior::State& m ) { return m.run.on; }
		limen::stl::string playing( const limen::AmbientSoundBehavior::State& m ) { return m.run.file; }
	}
	static limen::init::Registration nativeAmbientSoundBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::AmbientSoundBehavior::State>( ext::lua::state.lua_state(), "AmbientSoundBehavior::State" )
				.field<&limen::AmbientSoundBehavior::State::sound>( "sound" )
				.field<&limen::AmbientSoundBehavior::State::on>( "on" )
				.method<&binds::sounding>( "sounding" )
				.method<&binds::playing>( "playing" )
				.done();
		} );
	} );
}
