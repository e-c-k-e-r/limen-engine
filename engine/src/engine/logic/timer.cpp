#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TimerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TimerBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TimerBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float LEAST = 0.01f;
	enum Changes : uint32_t { WHEN = 1 }; // next fire time

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// a FireTimer sent to itself in `in` seconds; the generation drops earlier ones
	void schedule( limen::Object& self, State& m, float in ) {
		auto& run = m.run;
		in = std::max( 0.0f, in );
		++run.generation;
		run.next = ::now( self ) + in;
		limen::io::Message fire;
		fire.input = "FireTimer";
		fire.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		fire.caller = self.uid();
		limen::io::input( self, fire, in );
	}
	void stop( State& m ) { ++m.run.generation; m.run.next = -1.0; }
	// the timer is the activator, as in Source
	void fire( limen::Object& self, State& m ) {
		if ( !m.enabled ) return;
		const char* output = "OnTimer";
		if ( m.oscillate ) { output = m.run.high ? "OnTimerHigh" : "OnTimerLow"; m.run.high = !m.run.high; }
		limen::io::fire( self, output, {}, self.uid() );
		::schedule( self, m, limen::TimerBehavior::interval( m ) );
	}
	void enable( limen::Object& self, State& m, bool on ) {
		m.enabled = on;
		if ( on ) ::schedule( self, m, limen::TimerBehavior::interval( m ) ); else ::stop( m );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( !( property.changes & WHEN ) ) return;
		if ( m.enabled ) ::schedule( self, m, limen::TimerBehavior::interval( m ) ); else ::stop( m );
	}
	static limen::StaticInitialization timerProperties( []{ limen::property::bind<limen::TimerBehavior::State>( ::changed ); } );
}

float limen::TimerBehavior::interval( const State& m ) {
	if ( m.random.y > 0.0f ) return m.random.x + ( m.random.y - m.random.x ) * ( (float) std::rand() / (float) RAND_MAX );
	return std::max( LEAST, m.interval );
}

void limen::TimerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.interval = std::max( LEAST, m.interval );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "Enable", Kind::NONE, "it runs, from now", [=]( limen::Entity& e, const limen::io::Message& ) { ::enable( e.as<limen::Object>(), meta( e ), true ); } );
	in( "Disable", Kind::NONE, "it stops", [=]( limen::Entity& e, const limen::io::Message& ) { ::enable( e.as<limen::Object>(), meta( e ), false ); } );
	in( "Toggle", Kind::NONE, "it stops if it runs, else runs", [=]( limen::Entity& e, const limen::io::Message& ) { ::enable( e.as<limen::Object>(), meta( e ), !meta( e ).enabled ); } );
	in( "FireTimer", Kind::NONE, "it fires now (where it is enabled), its next an interval on", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller == e.uid() && msg.parameter.kind == Kind::INT && (uint32_t) msg.parameter.integer != m.run.generation ) return; // stale: from before a reset
		::fire( e.as<limen::Object>(), m );
	} );
	in( "ResetTimer", Kind::NONE, "its next fire is an interval from now (where it is enabled)", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); if ( m.enabled ) ::schedule( e.as<limen::Object>(), m, interval( m ) ); } );
	in( "RefireTime", Kind::FLOAT, "seconds between its fires, from now", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		const float to = std::max( LEAST, msg.parameter.number );
		if ( to == m.interval ) return;
		m.interval = to;
		if ( m.enabled ) ::schedule( e.as<limen::Object>(), m, interval( m ) );
	} );
	in( "LowerRandomBound", Kind::FLOAT, "the least of a random interval", [=]( limen::Entity& e, const limen::io::Message& msg ) { meta( e ).random.x = msg.parameter.number; } );
	in( "UpperRandomBound", Kind::FLOAT, "the most of a random interval (0: its interval, not random)", [=]( limen::Entity& e, const limen::io::Message& msg ) { meta( e ).random.y = msg.parameter.number; } );
	in( "AddToTimer", Kind::FLOAT, "its next fire is so many seconds later", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		auto& self = e.as<limen::Object>();
		if ( m.enabled && m.run.next >= 0.0 ) ::schedule( self, m, (float) ( m.run.next - ::now( self ) ) + msg.parameter.number );
	} );
	in( "SubtractFromTimer", Kind::FLOAT, "its next fire is so many seconds sooner (now at the soonest)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		auto& self = e.as<limen::Object>();
		if ( m.enabled && m.run.next >= 0.0 ) ::schedule( self, m, (float) ( m.run.next - ::now( self ) ) - msg.parameter.number );
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnTimer", "its interval has gone by" }, { "OnTimerHigh", "its interval has gone by (oscillating: every other time)" }, { "OnTimerLow", "its interval has gone by (oscillating: every other time, the first)" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );

	limen::io::atStart( self, []( limen::Entity& e ) {
		auto& m = e.getComponent<State>();
		if ( m.enabled && m.run.next < 0.0 ) ::schedule( e.as<limen::Object>(), m, interval( m ) );
	} );
}
void limen::TimerBehavior::tick( limen::Object& self ) {}
void limen::TimerBehavior::render( limen::Object& self ) {}
void limen::TimerBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TimerBehavior::State::properties() {
	using Self = limen::TimerBehavior::State;
	static const auto table = limen::property::table<Self>( "timer", {
		LIMEN_PROPERTY( enabled, "timer.enabled", "running" ).effects( WHEN ),
		LIMEN_PROPERTY( interval, "timer.interval", "interval, seconds" ).min( LEAST ).effects( WHEN ),
		LIMEN_PROPERTY( random, "timer.random", "random interval range, seconds (if max > 0)" ).effects( WHEN ),
		LIMEN_PROPERTY( oscillate, "timer.oscillate", "alternate OnTimerLow/High, not OnTimer" ),
	} );
	return table;
}
// runtime state: seconds to the next fire, and whether it is OnTimerHigh
void limen::TimerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.next < 0.0 && !run.high ) return;
	writer.u8( 2 );
	writer.u8( run.high ? 1 : 0 );
	writer.f32( run.next < 0.0 ? -1.0f : (float) std::max( 0.0, run.next - ::now( self ) ) );
}
void limen::TimerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version == 2 ) {
		const bool high = reader.u8() != 0;
		const float left = reader.f32();
		if ( !reader.ok() ) return;
		run.high = high;
		::stop( *this );
		if ( enabled && left >= 0.0f ) ::schedule( self, *this, left );
		return;
	}
	if ( version != 1 ) return; // 1 also held its properties
	const uint8_t flags = reader.u8();
	const float every = reader.f32(), lower = reader.f32(), upper = reader.f32(), left = reader.f32();
	if ( !reader.ok() ) return;
	enabled = flags & 1;
	run.high = flags & 2;
	interval = std::max( LEAST, every );
	random = { lower, upper };
	::stop( *this );
	if ( enabled && left >= 0.0f ) ::schedule( self, *this, left );
}
