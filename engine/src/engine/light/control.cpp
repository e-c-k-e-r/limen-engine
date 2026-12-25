#include "control.h"
#include <limen/engine/description/description.h>
#include <limen/engine/light/behavior.h>
#include "../audio/ambient/behavior.h"

#include <limen/engine/io/io.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cctype>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::LightControlBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LightControlBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::LightControlBehavior::State;
	using Lights = limen::LightControlBehavior::Lights;
	using Kind = limen::io::Kind;
	constexpr double STEP = 0.1; // seconds per pattern letter

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	char letterOf( char c ) { c = (char) std::tolower( (unsigned char) c ); return c < 'a' ? 'a' : c > 'z' ? 'z' : c; }
	float levelOfLetter( char c ) { return ( letterOf( c ) - 'a' ) / 12.0f; }
	limen::stl::string patternOf( const limen::stl::string& text ) { const auto p = limen::string::lowercase( limen::string::trim( text ) ); return p.empty() ? limen::stl::string( "m" ) : p; }
	// a pattern whose level varies
	bool changes( const limen::stl::string& pattern ) { return std::any_of( pattern.begin(), pattern.end(), [&]( char c ) { return letterOf( c ) != letterOf( pattern.front() ); } ); }
	// a fade's letter at a time: a step toward its end each `fade` seconds, the first at once; 0: over
	char faded( const State& m, double seconds ) {
		const auto& run = m.run;
		if ( !run.to ) return 0;
		const int steps = 1 + (int) std::floor( std::max( 0.0, seconds - run.faded ) / std::max( 0.01f, m.fade ) + 1.0e-6 );
		const int from = letterOf( run.letter ), to = letterOf( run.to );
		const int at = from < to ? from + steps : from - steps;
		if ( from == to || ( from < to ? at >= to : at <= to ) ) return 0;
		return (char) at;
	}

	// the lights it drives: its entity's, or its children's
	template<typename F> void eachLight( limen::Object& self, const State& m, F&& f ) {
		if ( m.lights == Lights::SELF ) { if ( self.hasComponent<limen::LightBehavior::State>() ) f( self.getComponent<limen::LightBehavior::State>() ); return; }
		for ( auto* child : self.getChildren() ) if ( child && child->hasComponent<limen::LightBehavior::State>() ) f( child->getComponent<limen::LightBehavior::State>() );
	}
	void layered( limen::Object& self, int32_t layer, float level ) {
		limen::Object* root = nullptr;
		limen::graph::nodeOf( self, &root );
		if ( root ) limen::graph::setLightLevel( limen::graph::holderOf( *root ), layer, level );
		else if ( !limen::scene::scenes.empty() ) limen::graph::setLightLevel( layer, level );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& m = entity.getComponent<State>();
		if ( property.name == "lightControl.pattern" ) { m.pattern = ::patternOf( m.pattern ); m.run.to = 0; }
		if ( property.name == "lightControl.on" ) limen::LightControlBehavior::set( entity.as<limen::Object>(), m.on );
		entity.wake();
	}
	static limen::init::Registration lightControlProperties( []{ limen::property::bind<limen::LightControlBehavior::State>( ::changed ); } );
}

float limen::LightControlBehavior::levelOf( const limen::stl::string& pattern, double seconds ) {
	if ( pattern.empty() ) return 1.0f;
	const size_t at = (size_t) std::max( 0.0, std::floor( seconds / STEP + 1.0e-6 ) ) % pattern.size();
	return ::levelOfLetter( pattern[at] );
}
float limen::LightControlBehavior::level( limen::Object& self, double seconds, double* next ) {
	auto& m = this->getComponent<State>();
	if ( next ) *next = -1.0;
	if ( !m.on ) return 0.0f;
	if ( const char letter = ::faded( m, seconds ) ) {
		if ( next ) *next = m.run.faded + std::ceil( ( seconds - m.run.faded ) / std::max( 0.01f, m.fade ) + 1.0e-6 ) * std::max( 0.01f, m.fade );
		return ::levelOfLetter( letter );
	}
	if ( next && ::changes( m.pattern ) ) *next = ( std::floor( seconds / STEP + 1.0e-6 ) + 1.0 ) * STEP;
	return levelOf( m.pattern, seconds );
}
void limen::LightControlBehavior::advance( limen::Object& self, double seconds ) {
	auto& m = this->getComponent<State>();
	if ( m.run.to && !::faded( m, seconds ) ) m.run.to = 0; // fade over: back to its pattern
	const float lit = level( self, seconds );
	::eachLight( self, m, [&]( limen::LightBehavior::State& light ) {
		if ( light.level == lit ) return;
		if ( light.level <= 0.0f && lit > 0.0f ) light.drawn.dirty = true; // its shadow map was not updated while dark
		light.level = lit;
	});
	m.run.lit = lit;
	if ( m.layer >= 0 && m.run.layered != lit ) { ::layered( self, m.layer, lit ); m.run.layered = lit; }
}
void limen::LightControlBehavior::set( limen::Object& self, bool on, size_t activator ) {
	auto& m = this->getComponent<State>();
	m.on = on;
	if ( !on ) m.run.to = 0; // ends a fade
	if ( this->hasComponent<limen::AmbientSoundBehavior::State>() ) limen::AmbientSoundBehavior::set( self, on );
	advance( self, ::now( self ) );
	self.wake();
}

void limen::LightControlBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.pattern = ::patternOf( m.pattern );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "TurnOn", Kind::NONE, "it is lit, as its pattern says", [=]( limen::Entity& e, const limen::io::Message& msg ) { set( e.as<limen::Object>(), true, msg.activator ); } );
	in( "TurnOff", Kind::NONE, "it is dark", [=]( limen::Entity& e, const limen::io::Message& msg ) { set( e.as<limen::Object>(), false, msg.activator ); } );
	in( "Toggle", Kind::NONE, "dark if it is lit, else lit", [=]( limen::Entity& e, const limen::io::Message& msg ) { set( e.as<limen::Object>(), !meta( e ).on, msg.activator ); } );
	in( "SetPattern", Kind::STRING, "its pattern, from now (a..z, a letter a tenth of a second): it is lit", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		m.pattern = ::patternOf( msg.parameter.text );
		m.run.to = 0;
		set( e.as<limen::Object>(), true, msg.activator );
	} );
	in( "FadeToPattern", Kind::STRING, "its pattern, after a letter at a time from its first letter to the new one's: it is lit", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		const auto pattern = ::patternOf( msg.parameter.text );
		m.run.letter = m.pattern.front();
		m.run.to = pattern.front();
		m.run.faded = ::now( e.as<limen::Object>() );
		m.pattern = pattern;
		set( e.as<limen::Object>(), true, msg.activator );
	} );
	// Dark's frob
	if ( m.use ) in( "Use", Kind::NONE, "a use: dark if it is lit, else lit, and what it is linked to is told which", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& self = e.as<limen::Object>();
		auto& m = meta( e );
		const size_t user = msg.activator ? msg.activator : msg.caller;
		if ( !m.sound.empty() ) limen::sound::play( self, m.sound, { .loop = false, .spatial = true, .unique = true } );
		set( self, !m.on, user );
		limen::io::signal( self, m.on, user );
	} );
}
void limen::LightControlBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	const double at = ::now( self );
	advance( self, at );
	double next = -1.0;
	level( self, at, &next );
	// asleep until its next letter or fade step; a steady one until an input
	// on the movers' channel: the light channel sleeps at once and would take it along
	if ( next < 0.0 ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
	else this->sleepUntil( limen::scene::SLEEP_MOVER, token, limen::time::simulation::current + std::max( 0.0, next - at ) );
}
static limen::init::Registration LightControlBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::LightControlBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::LightControlBehavior::render( limen::Object& self ) {}
void limen::LightControlBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::LightControlBehavior::State::properties() {
	using Self = limen::LightControlBehavior::State;
	static const auto table = limen::property::table<Self>( "lightControl", {
		LIMEN_PROPERTY( on, "lightControl.on", "lit" ),
		LIMEN_PROPERTY( pattern, "lightControl.pattern", "brightness, a letter per 0.1 s: a = off, m = normal, z = ~2x" ),
		LIMEN_PROPERTY( fade, "lightControl.fade", "seconds per letter in FadeToPattern" ).min( 0.01 ),
		LIMEN_PROPERTY( layer, "lightControl.layer", "lightmap layer; -1 = none" ),
		LIMEN_PROPERTY( lights, "lightControl.lights", "lights driven: its own or its children's" ).named( { { "self", 0 }, { "children", 1 } } ),
		LIMEN_PROPERTY( use, "lightControl.use", "use toggles it and signals links" ),
		LIMEN_PROPERTY( sound, "lightControl.sound", "use sound (file, script:, schema:, tags:)" ).file(),
	} );
	return table;
}
// nothing of its own: on and pattern are record properties, and a fade does not survive
void limen::LightControlBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
// an older record's on and pattern
void limen::LightControlBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool lit = reader.u8() != 0;
	const auto recorded = reader.string();
	if ( !reader.ok() ) return;
	pattern = ::patternOf( recorded );
	run.to = 0;
	limen::LightControlBehavior::set( self, lit );
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h: on, pattern
LIMEN_LUA_NATIVE( limen::LightControlBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::LightControlBehavior::State)
namespace {
	static limen::init::Registration nativeLightControlBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::LightControlBehavior::State>( ext::lua::state.lua_state(), "LightControlBehavior::State" )
				.field<&limen::LightControlBehavior::State::on>( "on" )
				.field<&limen::LightControlBehavior::State::pattern>( "pattern" )
				.done();
		} );
	} );
}
