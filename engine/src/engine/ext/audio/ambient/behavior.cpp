#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>

UF_BEHAVIOR_REGISTER_CPP(ext::AmbientSoundBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::AmbientSoundBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::AmbientSoundBehavior::Metadata;
	using Loop = ext::AmbientSoundBehavior::Loop;
	using Kind = uf::io::Kind;
	constexpr float STEP = 0.1f; // (a fade's)

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	// how loud and how high what plays is now
	void adjusted( uf::Object& self, Metadata& m ) { uf::sound::adjust( self, m.run.file, std::max( 0.0f, m.run.volume ) * m.run.gain, m.run.pitch ); }
	// its sound, from the start (what played of it before stopped)
	void start( uf::Object& self, Metadata& m ) {
		uf::sound::Resolved resolved;
		if ( !m.run.file.empty() ) { uf::sound::stop( self, m.run.file ); m.run.file.clear(); }
		if ( !uf::sound::resolve( m.sound, &self, resolved ) ) return;
		const bool loop = m.loop == Loop::YES || ( m.loop == Loop::AUTO && resolved.loop > 0 );
		const bool fileLoops = m.loop == Loop::AUTO && resolved.loop < 0;
		m.run.file = uf::sound::play( self, resolved, { .loop = loop, .spatial = m.spatial, .unique = true, .fileLoops = fileLoops,
			.volume = std::max( 0.0f, m.run.volume ) * m.run.gain, .pitch = m.run.pitch, .radius = m.radius > 0.0f ? m.radius : NAN } );
	}
	void silence( uf::Object& self, Metadata& m ) {
		uf::sound::stop( self, m.run.file );
		m.run.file.clear();
	}
	// its fade: from a share of its volume to another over a while, a step a tenth of a second (one sent before is dropped)
	void step( uf::Object& self, Metadata& m ) {
		uf::io::Message message;
		message.input = "Ramp";
		message.parameter = uf::io::Parameter::of( (int32_t) m.run.generation );
		message.caller = self.getUid();
		uf::io::input( self, message, STEP );
	}
	void ramp( uf::Object& self, Metadata& m, float from, float to, float seconds ) {
		++m.run.generation;
		m.run.from = from; m.run.to = to;
		m.run.faded = ::now( self ); m.run.fading = seconds;
		m.run.gain = seconds > 0.0f ? from : to;
		::adjusted( self, m );
		if ( seconds > 0.0f ) ::step( self, m );
		else if ( to <= 0.0f ) ::silence( self, m );
	}
	void ramped( uf::Object& self, Metadata& m ) {
		if ( m.run.fading <= 0.0f ) return;
		const float t = std::min( 1.0f, (float) ( ::now( self ) - m.run.faded ) / m.run.fading );
		m.run.gain = m.run.from + ( m.run.to - m.run.from ) * t;
		::adjusted( self, m );
		if ( t < 1.0f ) { ::step( self, m ); return; }
		m.run.fading = 0.0f;
		if ( m.run.to <= 0.0f ) ::silence( self, m ); // (faded out: it stops)
	}

	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& self = entity.as<uf::Object>();
		auto& m = self.getComponent<Metadata>();
		if ( property.name == "ambientSound.volume" ) { m.run.volume = m.volume; ::adjusted( self, m ); }
		if ( property.name == "ambientSound.pitch" ) { m.run.pitch = m.pitch; ::adjusted( self, m ); }
		if ( property.name == "ambientSound.on" ) ext::AmbientSoundBehavior::set( self, m.on );
		if ( property.name == "ambientSound.sound" && m.run.on ) ::start( self, m );
	}
	static uf::StaticInitialization ambientSoundProperties( []{ uf::property::bind<ext::AmbientSoundBehavior::Metadata>( ::changed ); } );
}

bool ext::AmbientSoundBehavior::loops( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.loop != Loop::AUTO ) return m.loop == Loop::YES;
	uf::sound::Resolved resolved;
	return !uf::sound::resolve( m.sound, &self, resolved ) || resolved.loop != 0; // (as its file says: Source's, a sound that is on or off)
}
void ext::AmbientSoundBehavior::play( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	if ( loops( self ) ) {
		if ( m.run.on && !m.run.file.empty() && m.run.to > 0.0f ) return; // (it sounds already)
		m.run.on = true;
	}
	const bool fading = m.fade.x > 0.0f;
	m.run.gain = fading ? 0.0f : 1.0f;
	m.run.fading = 0.0f; ++m.run.generation;
	m.run.to = 1.0f;
	::start( self, m );
	if ( fading ) ::ramp( self, m, 0.0f, 1.0f, m.fade.x );
}
void ext::AmbientSoundBehavior::stop( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	m.run.on = false;
	if ( m.run.file.empty() ) return;
	if ( m.fade.y > 0.0f ) ::ramp( self, m, m.run.gain, 0.0f, m.fade.y * m.run.gain );
	else { ++m.run.generation; m.run.fading = 0.0f; ::silence( self, m ); }
}
void ext::AmbientSoundBehavior::set( uf::Object& self, bool on ) {
	if ( !loops( self ) ) return;
	if ( on ) play( self ); else stop( self );
}

void ext::AmbientSoundBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	m.run.on = m.on; m.run.volume = m.volume; m.run.pitch = m.pitch;
	m.run.began = { m.on, m.volume, m.pitch };
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "PlaySound", Kind::NONE, "it plays (one that loops: unless it does; one that does not: again)", []( uf::Entity& e, const uf::io::Message& ) { play( e.as<uf::Object>() ); } );
	in( "StopSound", Kind::NONE, "it stops", []( uf::Entity& e, const uf::io::Message& ) { stop( e.as<uf::Object>() ); } );
	in( "ToggleSound", Kind::NONE, "it stops if it loops and plays, else it plays", [=]( uf::Entity& e, const uf::io::Message& ) {
		auto& self = e.as<uf::Object>();
		if ( loops( self ) && meta( e ).run.on ) stop( self ); else play( self );
	} );
	in( "Volume", Kind::FLOAT, "how loud (times its volume units)", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); m.run.volume = std::max( 0.0f, msg.parameter.number * m.volumeUnits ); ::adjusted( e.as<uf::Object>(), m ); } );
	in( "Pitch", Kind::FLOAT, "how high (times its pitch units)", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); m.run.pitch = std::max( 0.01f, msg.parameter.number * m.pitchUnits ); ::adjusted( e.as<uf::Object>(), m ); } );
	in( "FadeIn", Kind::FLOAT, "it plays from silent to its volume over these seconds", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& self = e.as<uf::Object>();
		auto& m = meta( e );
		if ( m.run.file.empty() || ( loops( self ) && !m.run.on ) ) { const auto had = m.fade.x; m.fade.x = 0.0f; play( self ); m.fade.x = had; }
		::ramp( self, m, 0.0f, 1.0f, std::max( 0.0f, msg.parameter.number ) );
	} );
	in( "FadeOut", Kind::FLOAT, "it goes silent over these seconds, and stops", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& self = e.as<uf::Object>();
		auto& m = meta( e );
		m.run.on = false;
		if ( !m.run.file.empty() ) ::ramp( self, m, m.run.gain, 0.0f, std::max( 0.0f, msg.parameter.number ) );
	} );
	in( "Ramp", Kind::INT, "(its fade's next step)", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller != e.getUid() || (uint32_t) msg.parameter.integer != m.run.generation ) return;
		::ramped( e.as<uf::Object>(), m );
	} );
	// (Dark's: what its links send it)
	if ( !uf::description::said( self, "io.signals" ).empty() ) {
		in( "TurnOn", Kind::NONE, "as PlaySound", []( uf::Entity& e, const uf::io::Message& ) { play( e.as<uf::Object>() ); } );
		in( "TurnOff", Kind::NONE, "as StopSound", []( uf::Entity& e, const uf::io::Message& ) { stop( e.as<uf::Object>() ); } );
	}
	// (it sounds once everything is made, its emitter too; as its record says where it had one)
	uf::io::atStart( self, []( uf::Entity& e ) { auto& m = e.getComponent<Metadata>(); if ( m.run.on && !m.run.restored && m.run.file.empty() ) play( e.as<uf::Object>() ); } );
}
void ext::AmbientSoundBehavior::tick( uf::Object& self ) {}
void ext::AmbientSoundBehavior::render( uf::Object& self ) {}
void ext::AmbientSoundBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::AmbientSoundBehavior::Metadata::properties() {
	using Self = ext::AmbientSoundBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "ambientSound", {
		UF_PROPERTY( sound, "ambientSound.sound", "sound (file, script:, schema:, tags:)" ),
		UF_PROPERTY( on, "ambientSound.on", "playing at start" ),
		UF_PROPERTY( loop, "ambientSound.loop", "loop; auto = as the file or schema says" ).named( { { "auto", 0 }, { "yes", 1 }, { "no", 2 } } ),
		UF_PROPERTY( spatial, "ambientSound.spatial", "positional (else everywhere)" ),
		UF_PROPERTY( volume, "ambientSound.volume", "volume" ).min( 0 ),
		UF_PROPERTY( radius, "ambientSound.radius", "audible radius, metres; 0 = the sound's" ).min( 0 ),
		UF_PROPERTY( pitch, "ambientSound.pitch", "pitch; 1 = unchanged" ).min( 0.01 ),
		UF_PROPERTY( fade, "ambientSound.fade", "fade in/out, seconds" ),
		UF_PROPERTY( volumeUnits, "ambientSound.volumeUnits", "volume per unit of Volume" ).min( 0 ),
		UF_PROPERTY( pitchUnits, "ambientSound.pitchUnits", "pitch per unit of Pitch" ).min( 0 ),
	} );
	return table;
}
// what a record keeps: nothing while it is as it was made; else whether it sounds (played again as it is made again, not what of it had played), how loud and high
void ext::AmbientSoundBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( run.on == run.began.on && run.volume == run.began.volume && run.pitch == run.began.pitch ) return;
	writer.u8( 1 );
	writer.u8( run.on );
	writer.f32( run.volume );
	writer.f32( run.pitch );
}
void ext::AmbientSoundBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool sounding = reader.u8() != 0;
	const float loud = reader.f32(), high = reader.f32();
	if ( !reader.ok() ) return;
	run.volume = loud; run.pitch = high;
	run.restored = true;
	if ( sounding ) ext::AmbientSoundBehavior::play( self ); else ext::AmbientSoundBehavior::stop( self );
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h): what it says, and whether it sounds and what plays
UF_LUA_NATIVE( ext::AmbientSoundBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::AmbientSoundBehavior::Metadata)
namespace {
	namespace binds {
		bool sounding( const ext::AmbientSoundBehavior::Metadata& m ) { return m.run.on; }
		uf::stl::string playing( const ext::AmbientSoundBehavior::Metadata& m ) { return m.run.file; }
	}
	static uf::StaticInitialization nativeAmbientSoundBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::AmbientSoundBehavior::Metadata>( ext::lua::state.lua_state(), "AmbientSoundBehavior::Metadata" )
				.field<&ext::AmbientSoundBehavior::Metadata::sound>( "sound" )
				.field<&ext::AmbientSoundBehavior::Metadata::on>( "on" )
				.method<&binds::sounding>( "sounding" )
				.method<&binds::playing>( "playing" )
				.done();
		} );
	} );
}
