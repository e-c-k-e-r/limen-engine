#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cstdlib>

UF_BEHAVIOR_REGISTER_CPP(ext::TimerBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::TimerBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::TimerBehavior::Metadata;
	using Kind = uf::io::Kind;
	constexpr float LEAST = 0.01f;
	enum Changes : uint32_t { WHEN = 1 }; // (when it fires next)

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	// its next fire `in` seconds from now: a FireTimer it sends itself, with a generation (one sent before is dropped)
	void schedule( uf::Object& self, Metadata& m, float in ) {
		auto& run = m.run;
		in = std::max( 0.0f, in );
		++run.generation;
		run.next = ::now( self ) + in;
		uf::io::Message fire;
		fire.input = "FireTimer";
		fire.parameter = uf::io::Parameter::of( (int32_t) run.generation );
		fire.caller = self.getUid();
		uf::io::input( self, fire, in );
	}
	void stop( Metadata& m ) { ++m.run.generation; m.run.next = -1.0; }
	// its output (the timer is the activator, as Source's), and its next
	void fire( uf::Object& self, Metadata& m ) {
		if ( !m.enabled ) return;
		const char* output = "OnTimer";
		if ( m.oscillate ) { output = m.run.high ? "OnTimerHigh" : "OnTimerLow"; m.run.high = !m.run.high; }
		uf::io::fire( self, output, {}, self.getUid() );
		::schedule( self, m, ext::TimerBehavior::interval( m ) );
	}
	void enable( uf::Object& self, Metadata& m, bool on ) {
		m.enabled = on;
		if ( on ) ::schedule( self, m, ext::TimerBehavior::interval( m ) ); else ::stop( m );
	}

	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& self = entity.as<uf::Object>();
		auto& m = self.getComponent<Metadata>();
		if ( !( property.changes & WHEN ) ) return;
		if ( m.enabled ) ::schedule( self, m, ext::TimerBehavior::interval( m ) ); else ::stop( m );
	}
	static uf::StaticInitialization timerProperties( []{ uf::property::bind<ext::TimerBehavior::Metadata>( ::changed ); } );
}

float ext::TimerBehavior::interval( const Metadata& m ) {
	if ( m.random.y > 0.0f ) return m.random.x + ( m.random.y - m.random.x ) * ( (float) std::rand() / (float) RAND_MAX );
	return std::max( LEAST, m.interval );
}

void ext::TimerBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	m.interval = std::max( LEAST, m.interval );
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "Enable", Kind::NONE, "it runs, from now", [=]( uf::Entity& e, const uf::io::Message& ) { ::enable( e.as<uf::Object>(), meta( e ), true ); } );
	in( "Disable", Kind::NONE, "it stops", [=]( uf::Entity& e, const uf::io::Message& ) { ::enable( e.as<uf::Object>(), meta( e ), false ); } );
	in( "Toggle", Kind::NONE, "it stops if it runs, else runs", [=]( uf::Entity& e, const uf::io::Message& ) { ::enable( e.as<uf::Object>(), meta( e ), !meta( e ).enabled ); } );
	in( "FireTimer", Kind::NONE, "it fires now (where it is enabled), its next an interval on", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller == e.getUid() && msg.parameter.kind == Kind::INT && (uint32_t) msg.parameter.integer != m.run.generation ) return; // (one of before a reset)
		::fire( e.as<uf::Object>(), m );
	} );
	in( "ResetTimer", Kind::NONE, "its next fire is an interval from now (where it is enabled)", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); if ( m.enabled ) ::schedule( e.as<uf::Object>(), m, interval( m ) ); } );
	in( "RefireTime", Kind::FLOAT, "seconds between its fires, from now", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		const float to = std::max( LEAST, msg.parameter.number );
		if ( to == m.interval ) return;
		m.interval = to;
		if ( m.enabled ) ::schedule( e.as<uf::Object>(), m, interval( m ) );
	} );
	in( "LowerRandomBound", Kind::FLOAT, "the least of a random interval", [=]( uf::Entity& e, const uf::io::Message& msg ) { meta( e ).random.x = msg.parameter.number; } );
	in( "UpperRandomBound", Kind::FLOAT, "the most of a random interval (0: its interval, not random)", [=]( uf::Entity& e, const uf::io::Message& msg ) { meta( e ).random.y = msg.parameter.number; } );
	in( "AddToTimer", Kind::FLOAT, "its next fire is so many seconds later", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		auto& self = e.as<uf::Object>();
		if ( m.enabled && m.run.next >= 0.0 ) ::schedule( self, m, (float) ( m.run.next - ::now( self ) ) + msg.parameter.number );
	} );
	in( "SubtractFromTimer", Kind::FLOAT, "its next fire is so many seconds sooner (now at the soonest)", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		auto& self = e.as<uf::Object>();
		if ( m.enabled && m.run.next >= 0.0 ) ::schedule( self, m, (float) ( m.run.next - ::now( self ) ) - msg.parameter.number );
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnTimer", "its interval has gone by" }, { "OnTimerHigh", "its interval has gone by (oscillating: every other time)" }, { "OnTimerLow", "its interval has gone by (oscillating: every other time, the first)" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );

	// it runs from its scene's start
	uf::io::atStart( self, []( uf::Entity& e ) {
		auto& m = e.getComponent<Metadata>();
		if ( m.enabled && m.run.next < 0.0 ) ::schedule( e.as<uf::Object>(), m, interval( m ) );
	} );
}
void ext::TimerBehavior::tick( uf::Object& self ) {}
void ext::TimerBehavior::render( uf::Object& self ) {}
void ext::TimerBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::TimerBehavior::Metadata::properties() {
	using Self = ext::TimerBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "timer", {
		UF_PROPERTY( enabled, "timer.enabled", "running" ).effects( WHEN ),
		UF_PROPERTY( interval, "timer.interval", "interval, seconds" ).min( LEAST ).effects( WHEN ),
		UF_PROPERTY( random, "timer.random", "random interval range, seconds (if max > 0)" ).effects( WHEN ),
		UF_PROPERTY( oscillate, "timer.oscillate", "alternate OnTimerLow/High, not OnTimer" ),
	} );
	return table;
}
// what a record keeps of it besides its properties (whether it runs, how often): its next firing, and which way it fires next
void ext::TimerBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( run.next < 0.0 && !run.high ) return;
	writer.u8( 2 );
	writer.u8( run.high ? 1 : 0 );
	writer.f32( run.next < 0.0 ? -1.0f : (float) std::max( 0.0, run.next - ::now( self ) ) );
}
void ext::TimerBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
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
	if ( version != 1 ) return; // (an older record's: its properties too)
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
