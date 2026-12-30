#include "behavior.h"
#include <limen/utils/math/random.h>
#include <limen/engine/description/description.h>

#include <limen/engine/graph/visibility.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::FlipbookBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FlipbookBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::FlipbookBehavior::State;
	using End = limen::FlipbookBehavior::End;
	using Signals = limen::FlipbookBehavior::Signals;
	using Kind = limen::io::Kind;
	constexpr float LEAST = 0.001f; // seconds each shows at the least, a millisecond
	constexpr int MOST = 4096; // steps at once at the most, after a long frame
	enum Changes : uint32_t { RUN = 1, FRAME = 2 };

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	float rateOf( const State& m ) { return std::max( LEAST, m.rate ); }
	int32_t lastOf( const State& m ) { return std::max<int32_t>( 0, (int32_t) m.models.size() - 1 ); }
	// its next Step sent to itself as its time comes; the generation drops earlier ones
	void schedule( limen::Object& self, State& m ) {
		auto& run = m.run;
		++run.generation;
		limen::io::Message step;
		step.input = "Step";
		step.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		step.caller = self.uid();
		limen::io::input( self, step, std::max( 0.0f, ::rateOf( m ) - run.carry ) );
	}
	// its model now; an empty slot (a model that could not be read) draws nothing
	void show( limen::Object& self, State& m ) {
		if ( m.models.empty() ) return;
		m.run.shown = true;
		const auto& key = m.models[std::clamp<int32_t>( m.run.frame, 0, ::lastOf( m ) )];
		limen::Object* root = NULL;
		const auto* node = limen::graph::nodeOf( self, &root );
		if ( node && root && key.empty() != m.run.hidden ) { m.run.hidden = key.empty(); limen::graph::setHidden( *root, *node, m.run.hidden ); }
		if ( !key.empty() ) limen::graph::drawWith( self, key );
	}
	// a step by its end's rule; false: it stops at the end it is at
	bool step( State& m ) {
		auto& run = m.run;
		const int32_t last = ::lastOf( m );
		if ( m.random ) {
			if ( last < 1 ) return true;
			int32_t to = run.frame;
			while ( to == run.frame ) to = (int) limen::random::below( (size_t) last + 1 );
			run.frame = to;
			return true;
		}
		if ( run.reverse ? run.frame > 0 : run.frame < last ) { run.frame += run.reverse ? -1 : 1; return true; }
		const bool atLast = !run.reverse;
		if ( m.end == End::STOP || ( m.end == End::RETURN && !atLast ) ) return false;
		if ( m.end == End::LOOP ) { run.frame = atLast ? 0 : last; return true; }
		run.frame = std::clamp<int32_t>( atLast ? last - 1 : 1, 0, last );
		run.reverse = !run.reverse;
		return true;
	}
	// the steps its time since the last has room for, then the next, or OnEnd where it stopped
	void advance( limen::Object& self, State& m ) {
		auto& run = m.run;
		if ( !run.on ) return;
		const double at = ::now( self );
		const float rate = ::rateOf( m );
		float time = run.carry + (float) std::max( 0.0, at - run.last );
		run.last = at;
		bool going = true, stepped = false;
		for ( int steps = 0; going && time + 1.0e-4f >= rate && steps < MOST; ++steps ) { time -= rate; going = ::step( m ); stepped = true; } // (a clock's rounding is no step short)
		if ( stepped ) ::show( self, m );
		if ( going ) { run.carry = std::clamp( time, 0.0f, rate ); ::schedule( self, m ); return; }
		run.on = false; run.carry = 0.0f; ++run.generation;
		limen::io::fire( self, "OnEnd", {}, self.uid() );
	}
	// from its properties: where it starts, and stepping from its scene's start if it is on, unless its record says otherwise
	void begin( limen::Object& self, State& m ) {
		m.run.frame = std::clamp<int32_t>( m.frame, 0, ::lastOf( m ) );
		m.run.reverse = m.reverse;
		if ( m.on ) limen::io::atStart( self, []( limen::Entity& e ) { auto& m = e.getComponent<State>(); if ( m.on && !m.run.restored ) limen::FlipbookBehavior::start( e.as<limen::Object>() ); } );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( property.changes & RUN ) { m.run.reverse = m.reverse; if ( m.on ) limen::FlipbookBehavior::start( self ); else limen::FlipbookBehavior::stop( self ); }
		if ( property.changes & FRAME ) { m.run.frame = std::clamp<int32_t>( m.frame, 0, ::lastOf( m ) ); ::show( self, m ); }
	}
	static limen::init::Registration flipbookProperties( []{ limen::property::bind<limen::FlipbookBehavior::State>( ::changed ); } );
}

void limen::FlipbookBehavior::go( limen::Object& self, bool forward ) {
	auto& m = this->getComponent<State>();
	m.run.reverse = !forward;
	limen::FlipbookBehavior::start( self );
}
void limen::FlipbookBehavior::start( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.on ) return;
	m.run.on = true;
	m.run.carry = 0.0f;
	m.run.last = ::now( self );
	::schedule( self, m );
}
void limen::FlipbookBehavior::stop( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	m.run.on = false;
	m.run.carry = 0.0f;
	++m.run.generation;
}

void limen::FlipbookBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "Forward", "it steps toward the last", []( limen::Entity& e, const limen::io::Message& ) { go( e.as<limen::Object>(), true ); } );
	in( "Reverse", "it steps toward the first", []( limen::Entity& e, const limen::io::Message& ) { go( e.as<limen::Object>(), false ); } );
	in( "Start", "it steps on the way it was going", []( limen::Entity& e, const limen::io::Message& ) { start( e.as<limen::Object>() ); } );
	in( "Stop", "it stops where it is", []( limen::Entity& e, const limen::io::Message& ) { stop( e.as<limen::Object>() ); } );
	in( "Toggle", "stepping, it turns round; else it starts", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); if ( m.run.on ) m.run.reverse = !m.run.reverse; else start( e.as<limen::Object>() ); } );
	in( "Step", "(its next step)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller != e.uid() || msg.parameter.kind != Kind::INT || (uint32_t) msg.parameter.integer != m.run.generation ) return; // stale, or not its own
		::advance( e.as<limen::Object>(), m );
	} );
	// TurnOn and TurnOff, where it takes signals (io.signals)
	if ( m.signals != Signals::NONE && limen::description::sets( self, "io.signals" ) ) {
		const bool forward = m.signals == Signals::FORWARD;
		in( "TurnOn", forward ? "as Forward" : "as Reverse", [=]( limen::Entity& e, const limen::io::Message& ) { go( e.as<limen::Object>(), forward ); } );
		in( "TurnOff", forward ? "as Reverse" : "as Forward", [=]( limen::Entity& e, const limen::io::Message& ) { go( e.as<limen::Object>(), !forward ); } );
	}
	// a use of it: its next shown, round from its last (taken only where it says: Use is otherwise its user's)
	if ( m.use ) in( "Use", "its next shown, its first after its last", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		if ( m.models.empty() ) return;
		m.run.frame = ( std::clamp<int32_t>( m.run.frame, 0, ::lastOf( m ) ) + 1 ) % (int32_t) m.models.size();
		::show( e.as<limen::Object>(), m );
	} );
	limen::io::declare( self, limen::io::Output{ "OnEnd", Kind::NONE, "it stopped at an end" } );
	::begin( self, m );
}
void limen::FlipbookBehavior::tick( limen::Object& self ) {}
void limen::FlipbookBehavior::render( limen::Object& self ) {}
void limen::FlipbookBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::FlipbookBehavior::State::properties() {
	using Self = limen::FlipbookBehavior::State;
	static const auto table = limen::property::table<Self>( "flipbook", {
		LIMEN_PROPERTY( models, "flipbook.models", "meshes of its graph, by key, drawn in turn; none: nothing drawn" ),
		LIMEN_PROPERTY( rate, "flipbook.rate", "seconds each is drawn" ).min( LEAST ),
		LIMEN_PROPERTY( end, "flipbook.end", "at an end: stop there, loop round, bounce back, or return once and stop at the first" ).named( { { "stop", 0 }, { "loop", 1 }, { "bounce", 2 }, { "return", 3 } } ),
		LIMEN_PROPERTY( random, "flipbook.random", "each step another at random" ),
		LIMEN_PROPERTY( on, "flipbook.on", "stepping" ).effects( RUN ),
		LIMEN_PROPERTY( reverse, "flipbook.reverse", "toward the first" ).effects( RUN ),
		LIMEN_PROPERTY( frame, "flipbook.frame", "where it starts (set: drawn now)" ).min( 0 ).effects( FRAME ),
		LIMEN_PROPERTY( use, "flipbook.use", "a use of it shows its next, round from its last" ),
		LIMEN_PROPERTY( signals, "flipbook.signals", "what TurnOn and TurnOff do: none, forward (on steps forward, off back), or inverted" ).named( { { "none", 0 }, { "forward", 1 }, { "inverted", 2 } } ),
	} );
	return table;
}
// runtime state: where it is and shows, which way and whether it steps, how far to its next
void limen::FlipbookBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.on && !run.shown && run.frame == std::clamp<int32_t>( frame, 0, ::lastOf( *this ) ) && run.reverse == reverse ) return;
	writer.u8( 1 );
	writer.u8( ( run.on ? 1 : 0 ) | ( run.reverse ? 2 : 0 ) | ( run.shown ? 4 : 0 ) );
	writer.varint( (uint64_t) std::max<int32_t>( 0, run.frame ) );
	writer.f32( run.on ? std::min( run.carry + (float) std::max( 0.0, ::now( self ) - run.last ), ::rateOf( *this ) ) : 0.0f );
}
void limen::FlipbookBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint8_t flags = reader.u8();
	const int32_t at = (int32_t) reader.varint();
	const float carry = reader.f32();
	if ( !reader.ok() ) return;
	limen::FlipbookBehavior::stop( self );
	run.restored = true;
	run.frame = std::clamp<int32_t>( at, 0, ::lastOf( *this ) );
	run.reverse = flags & 2;
	if ( flags & 4 ) ::show( self, *this );
	if ( !( flags & 1 ) ) return;
	run.on = true;
	run.carry = std::clamp( carry, 0.0f, ::rateOf( *this ) );
	run.last = ::now( self );
	::schedule( self, *this );
}
