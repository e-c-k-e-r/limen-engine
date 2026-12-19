#include "control.h"
#include <uf/engine/description/description.h>
#include "behavior.h"
#include "../audio/ambient/behavior.h"

#include <uf/engine/io/io.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cctype>
#include <cmath>

UF_BEHAVIOR_REGISTER_CPP(ext::LightControlBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::LightControlBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::LightControlBehavior::Metadata;
	using Lights = ext::LightControlBehavior::Lights;
	using Kind = uf::io::Kind;
	constexpr double STEP = 0.1; // (a letter of a pattern)

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	char letterOf( char c ) { c = (char) std::tolower( (unsigned char) c ); return c < 'a' ? 'a' : c > 'z' ? 'z' : c; }
	float levelOfLetter( char c ) { return ( letterOf( c ) - 'a' ) / 12.0f; }
	uf::stl::string patternOf( const uf::stl::string& said ) { const auto p = uf::string::lowercase( uf::string::trim( said ) ); return p.empty() ? uf::stl::string( "m" ) : p; }
	// whether a pattern's level changes as it runs
	bool changes( const uf::stl::string& pattern ) { return std::any_of( pattern.begin(), pattern.end(), [&]( char c ) { return letterOf( c ) != letterOf( pattern.front() ); } ); }
	// a fade's letter at a time: a step toward its end each `fade` seconds, the first as it begins (0: it is over)
	char faded( const Metadata& m, double seconds ) {
		const auto& run = m.run;
		if ( !run.to ) return 0;
		const int steps = 1 + (int) std::floor( std::max( 0.0, seconds - run.faded ) / std::max( 0.01f, m.fade ) + 1.0e-6 );
		const int from = letterOf( run.letter ), to = letterOf( run.to );
		const int at = from < to ? from + steps : from - steps;
		if ( from == to || ( from < to ? at >= to : at <= to ) ) return 0;
		return (char) at;
	}

	// what it puts its level to: its entity's light, or its children's
	template<typename F> void eachLight( uf::Object& self, const Metadata& m, F&& f ) {
		if ( m.lights == Lights::SELF ) { if ( self.hasComponent<ext::LightBehavior::Metadata>() ) f( self.getComponent<ext::LightBehavior::Metadata>() ); return; }
		for ( auto* child : self.getChildren() ) if ( child && child->hasComponent<ext::LightBehavior::Metadata>() ) f( child->getComponent<ext::LightBehavior::Metadata>() );
	}
	void layered( uf::Object& self, int32_t layer, float level ) {
		pod::Graph* graph = nullptr;
		uf::graph::nodeOf( self, &graph );
		if ( graph ) uf::graph::setLightLevel( uf::graph::getStorage( *graph ), layer, level );
		else if ( !uf::scene::scenes.empty() ) uf::graph::setLightLevel( layer, level );
	}

	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& m = entity.getComponent<Metadata>();
		if ( property.name == "lightControl.pattern" ) { m.pattern = ::patternOf( m.pattern ); m.run.to = 0; }
		if ( property.name == "lightControl.on" ) ext::LightControlBehavior::set( entity.as<uf::Object>(), m.on );
		entity.wake();
	}
	static uf::StaticInitialization lightControlProperties( []{ uf::property::bind<ext::LightControlBehavior::Metadata>( ::changed ); } );
}

float ext::LightControlBehavior::levelOf( const uf::stl::string& pattern, double seconds ) {
	if ( pattern.empty() ) return 1.0f;
	const size_t at = (size_t) std::max( 0.0, std::floor( seconds / STEP + 1.0e-6 ) ) % pattern.size();
	return ::levelOfLetter( pattern[at] );
}
float ext::LightControlBehavior::level( uf::Object& self, double seconds, double* next ) {
	auto& m = this->getComponent<Metadata>();
	if ( next ) *next = -1.0;
	if ( !m.on ) return 0.0f;
	if ( const char letter = ::faded( m, seconds ) ) {
		if ( next ) *next = m.run.faded + std::ceil( ( seconds - m.run.faded ) / std::max( 0.01f, m.fade ) + 1.0e-6 ) * std::max( 0.01f, m.fade );
		return ::levelOfLetter( letter );
	}
	if ( next && ::changes( m.pattern ) ) *next = ( std::floor( seconds / STEP + 1.0e-6 ) + 1.0 ) * STEP;
	return levelOf( m.pattern, seconds );
}
void ext::LightControlBehavior::advance( uf::Object& self, double seconds ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.to && !::faded( m, seconds ) ) m.run.to = 0; // (its fade is over: its pattern)
	const float lit = level( self, seconds );
	::eachLight( self, m, [&]( ext::LightBehavior::Metadata& light ) {
		if ( light.level == lit ) return;
		if ( light.level <= 0.0f && lit > 0.0f ) light.drawn.dirty = true; // (its shadow map was not kept while it was dark)
		light.level = lit;
	});
	m.run.lit = lit;
	if ( m.layer >= 0 && m.run.layered != lit ) { ::layered( self, m.layer, lit ); m.run.layered = lit; }
}
void ext::LightControlBehavior::set( uf::Object& self, bool on, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	m.on = on;
	if ( !on ) m.run.to = 0; // (a fade ends with it)
	if ( this->hasComponent<ext::AmbientSoundBehavior::Metadata>() ) ext::AmbientSoundBehavior::set( self, on );
	advance( self, ::now( self ) );
	self.wake();
}

void ext::LightControlBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	m.pattern = ::patternOf( m.pattern );
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "TurnOn", Kind::NONE, "it is lit, as its pattern says", [=]( uf::Entity& e, const uf::io::Message& msg ) { set( e.as<uf::Object>(), true, msg.activator ); } );
	in( "TurnOff", Kind::NONE, "it is dark", [=]( uf::Entity& e, const uf::io::Message& msg ) { set( e.as<uf::Object>(), false, msg.activator ); } );
	in( "Toggle", Kind::NONE, "dark if it is lit, else lit", [=]( uf::Entity& e, const uf::io::Message& msg ) { set( e.as<uf::Object>(), !meta( e ).on, msg.activator ); } );
	in( "SetPattern", Kind::STRING, "its pattern, from now (a..z, a letter a tenth of a second): it is lit", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		m.pattern = ::patternOf( msg.parameter.text );
		m.run.to = 0;
		set( e.as<uf::Object>(), true, msg.activator );
	} );
	in( "FadeToPattern", Kind::STRING, "its pattern, after a letter at a time from its first letter to the new one's: it is lit", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		const auto pattern = ::patternOf( msg.parameter.text );
		m.run.letter = m.pattern.front();
		m.run.to = pattern.front();
		m.run.faded = ::now( e.as<uf::Object>() );
		m.pattern = pattern;
		set( e.as<uf::Object>(), true, msg.activator );
	} );
	// (Dark's: a frob)
	if ( m.use ) in( "Use", Kind::NONE, "a use: dark if it is lit, else lit, and what it is linked to is told which", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& self = e.as<uf::Object>();
		auto& m = meta( e );
		const size_t user = msg.activator ? msg.activator : msg.caller;
		if ( !m.sound.empty() ) uf::sound::play( self, m.sound, { .loop = false, .spatial = true, .unique = true } );
		set( self, !m.on, user );
		uf::io::signal( self, m.on, user );
	} );
}
void ext::LightControlBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	const double at = ::now( self );
	advance( self, at );
	double next = -1.0;
	level( self, at, &next );
	// (asleep until its level changes next: its next letter, a fade's next step; a steady one until it is told something. On the movers' channel, not its
	// light's, which sleeps at once and would put it to sleep with it)
	if ( next < 0.0 ) this->sleepAt( uf::scene::SLEEP_MOVER, token );
	else this->sleepUntil( uf::scene::SLEEP_MOVER, token, uf::time::simulation::current + std::max( 0.0, next - at ) );
}
static uf::StaticInitialization LightControlBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::LightControlBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::LightControlBehavior::render( uf::Object& self ) {}
void ext::LightControlBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::LightControlBehavior::Metadata::properties() {
	using Self = ext::LightControlBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "lightControl", {
		UF_PROPERTY( on, "lightControl.on", "lit" ),
		UF_PROPERTY( pattern, "lightControl.pattern", "brightness, a letter per 0.1 s: a = off, m = normal, z = ~2x" ),
		UF_PROPERTY( fade, "lightControl.fade", "seconds per letter in FadeToPattern" ).min( 0.01 ),
		UF_PROPERTY( layer, "lightControl.layer", "lightmap layer; -1 = none" ),
		UF_PROPERTY( lights, "lightControl.lights", "lights driven: its own or its children's" ).named( { { "self", 0 }, { "children", 1 } } ),
		UF_PROPERTY( use, "lightControl.use", "use toggles it and signals links" ),
		UF_PROPERTY( sound, "lightControl.sound", "use sound (file, script:, schema:, tags:)" ),
	} );
	return table;
}
// what a record keeps of it: nothing of its own (whether it is lit, its pattern: its record's properties; a fade is over)
void ext::LightControlBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
// (an older record's: whether it was lit and its pattern)
void ext::LightControlBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool lit = reader.u8() != 0;
	const auto said = reader.string();
	if ( !reader.ok() ) return;
	pattern = ::patternOf( said );
	run.to = 0;
	ext::LightControlBehavior::set( self, lit );
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h): whether it is lit, its pattern
UF_LUA_NATIVE( ext::LightControlBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::LightControlBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativeLightControlBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::LightControlBehavior::Metadata>( ext::lua::state.lua_state(), "LightControlBehavior::Metadata" )
				.field<&ext::LightControlBehavior::Metadata::on>( "on" )
				.field<&ext::LightControlBehavior::Metadata::pattern>( "pattern" )
				.done();
		} );
	} );
}
