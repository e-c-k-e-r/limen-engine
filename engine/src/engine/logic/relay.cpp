#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::RelayBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RelayBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::RelayBehavior::State;
	using Pass = limen::RelayBehavior::Pass;
	using Require = limen::RelayBehavior::Require;
	using Refire = limen::RelayBehavior::Refire;
	using Kind = limen::io::Kind;

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// a broadcast with no message delivers what each link names, as a fire does
	void fire( limen::Object& self, const char* output, size_t activator, float delay ) { limen::io::broadcast( self, { output }, "", {}, activator, delay ); }
	void along( limen::Object& self, const char* message, size_t activator, float delay ) {
		if ( !self.hasComponent<limen::io::Links>() ) return;
		const auto relations = self.getComponent<limen::io::Links>().signals; // a copy: the receivers may change them
		if ( !relations.empty() ) limen::io::broadcast( self, relations, message, {}, activator, delay );
	}
	// until it may pass again: its own delay plus its outputs' longest
	float longest( limen::Object& self, const State& m ) {
		float most = 0.0f;
		for ( const auto* link : limen::io::linksOf( self, "OnTrigger" ) ) most = std::max( most, link->delay );
		return most + std::max( 0.0f, m.delay );
	}
	bool holds( limen::Object& self, const State& m ) {
		if ( m.require != Require::QUEST && m.require != Require::NOT_QUEST ) return true;
		auto* state = limen::io::stateOf( self );
		const bool set = state && !m.quest.empty() && limen::io::quest( *state, m.quest ) != 0;
		return m.require == Require::QUEST ? set : !set;
	}
	// require all: passes on once every sender's last signal is on, off when one turns off; senders are the links' sources, away ones too, and any that sent
	void received( limen::Object& self, State& m, const limen::io::Message& msg, bool on ) {
		auto& run = m.run;
		run.lastSent[msg.from] = on;
		bool all = true;
		for ( const auto& [ from, was ] : run.lastSent ) all = all && was;
		if ( all && self.hasComponent<limen::io::Links>() ) {
			const auto relations = self.getComponent<limen::io::Links>().signals;
			for ( const auto& relation : relations ) for ( const auto& in : limen::io::incoming( self, relation ) ) {
				auto it = run.lastSent.find( in.from );
				if ( it == run.lastSent.end() || !it->second ) { all = false; break; }
			}
		}
		if ( all == run.on ) return;
		run.on = all;
		limen::RelayBehavior::pass( self, all ? Pass::ON : Pass::OFF, msg.activator );
	}
	// Source's EnableRefire, sent to itself after its last output
	void waitFor( limen::Object& self, State& m, float wait ) {
		auto& run = m.run;
		++run.generation;
		run.waiting = true;
		run.refireAt = ::now( self ) + wait;
		limen::io::Message back;
		back.input = "EnableRefire";
		back.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		back.caller = self.uid();
		limen::io::input( self, back, wait );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization relayProperties( []{ limen::property::bind<limen::RelayBehavior::State>( ::changed ); } );
}

bool limen::RelayBehavior::pass( limen::Object& self, Pass kind, size_t activator ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( !m.enabled || run.spent || run.waiting || !::holds( self, m ) ) return false;
	if ( m.once ) run.spent = true;
	if ( m.invert && kind != Pass::TOGGLE ) kind = kind == Pass::ON ? Pass::OFF : Pass::ON;
	const float delay = std::max( 0.0f, m.delay );
	if ( kind == Pass::ON ) ::fire( self, "OnTrigger", activator, delay );
	::along( self, kind == Pass::ON ? "TurnOn" : kind == Pass::OFF ? "TurnOff" : "Toggle", activator, delay );
	if ( m.refire == Refire::WAIT && !run.spent ) ::waitFor( self, m, ::longest( self, m ) + 0.001f );
	return true;
}

void limen::RelayBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	auto& links = limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "Trigger", Kind::NONE, "passes it on (OnTrigger), where it is enabled and not waiting to", []( limen::Entity& e, const limen::io::Message& msg ) { pass( e.as<limen::Object>(), Pass::ON, msg.activator ); } );
	in( "Enable", Kind::NONE, "it passes what it is told on", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).enabled = true; } );
	in( "Disable", Kind::NONE, "it passes nothing on", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).enabled = false; } );
	in( "Toggle", Kind::NONE, "enabled if it is not, else disabled (where it forwards: passed on)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( !m.forward ) { m.enabled = !m.enabled; return; }
		if ( m.require != Require::ALL ) pass( e.as<limen::Object>(), Pass::TOGGLE, msg.activator );
	} );
	in( "EnableRefire", Kind::NONE, "it may pass again before its last output is out", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller == e.uid() && msg.parameter.kind == Kind::INT && (uint32_t) msg.parameter.integer != m.run.generation ) return; // stale: from an earlier pass
		m.run.waiting = false; m.run.refireAt = -1.0;
	} );
	in( "CancelPending", Kind::NONE, "what it sent that waits is not delivered, and it may pass again", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		limen::io::cancel( e );
		++m.run.generation; m.run.waiting = false; m.run.refireAt = -1.0;
	} );
	// Dark's: signals from its links
	if ( !links.signals.empty() ) {
		const auto turned = [=]( limen::Entity& e, const limen::io::Message& msg, bool on ) {
			auto& m = meta( e );
			if ( m.require == Require::ALL ) ::received( e.as<limen::Object>(), m, msg, on );
			else pass( e.as<limen::Object>(), on ? Pass::ON : Pass::OFF, msg.activator );
		};
		in( "TurnOn", Kind::NONE, "passed on as on (inverted: off)", [=]( limen::Entity& e, const limen::io::Message& msg ) { turned( e, msg, true ); } );
		in( "TurnOff", Kind::NONE, "passed on as off (inverted: on)", [=]( limen::Entity& e, const limen::io::Message& msg ) { turned( e, msg, false ); } );
	}
	limen::io::declare( self, limen::io::Output{ "OnTrigger", Kind::NONE, "it passes something on" } );
	limen::io::declare( self, limen::io::Output{ "OnSpawn", Kind::NONE, "its scene has started" } );

	// OnSpawn once at scene start if linked; run.spawned is recorded
	if ( !limen::io::linksOf( self, "OnSpawn" ).empty() && !m.run.spawned ) limen::io::atStart( self, []( limen::Entity& e ) {
		auto& m = e.getComponent<State>();
		if ( m.run.spawned ) return;
		m.run.spawned = true;
		::fire( e.as<limen::Object>(), "OnSpawn", 0, 0.0f );
		if ( m.once ) m.run.spent = true;
	} );
}
void limen::RelayBehavior::tick( limen::Object& self ) {}
void limen::RelayBehavior::render( limen::Object& self ) {}
void limen::RelayBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::RelayBehavior::State::properties() {
	using Self = limen::RelayBehavior::State;
	static const auto table = limen::property::table<Self>( "relay", {
		LIMEN_PROPERTY( enabled, "relay.enabled", "passes inputs on" ),
		LIMEN_PROPERTY( once, "relay.once", "pass once only" ),
		LIMEN_PROPERTY( refire, "relay.refire", "wait: not until its longest delay passes; fast: at once" ).named( { { "wait", 0 }, { "fast", 1 } } ),
		LIMEN_PROPERTY( delay, "relay.delay", "delay, seconds (plus each link's)" ).min( 0 ),
		LIMEN_PROPERTY( invert, "relay.invert", "swap on and off" ),
		LIMEN_PROPERTY( require, "relay.require", "pass if: all (every input on), quest (bit set), notQuest" ).named( { { "none", 0 }, { "all", 1 }, { "quest", 2 }, { "notQuest", 3 } } ),
		LIMEN_PROPERTY( quest, "relay.quest", "quest bit to check" ),
		LIMEN_PROPERTY( forward, "relay.forward", "pass Toggle on, not toggle itself" ),
	} );
	return table;
}
// runtime state: spent, waiting, each sender's last signal
void limen::RelayBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.spent && !run.spawned && !run.waiting && run.lastSent.empty() ) return;
	writer.u8( 2 );
	writer.u8( ( run.spent ? 2 : 0 ) | ( run.spawned ? 4 : 0 ) | ( run.on ? 8 : 0 ) );
	writer.f32( run.waiting ? (float) std::max( 0.0, run.refireAt - ::now( self ) ) : -1.0f );
	writer.varint( run.lastSent.size() );
	for ( const auto& [ from, on ] : run.lastSent ) { writer.string( from ); writer.u8( on ); }
}
void limen::RelayBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8(); // 1 also held enabled
	if ( version != 1 && version != 2 ) return;
	const uint8_t flags = reader.u8();
	const float wait = reader.f32();
	limen::stl::unordered_map<limen::stl::string, bool> from;
	const uint64_t count = reader.varint();
	for ( uint64_t i = 0; i < count && reader.ok(); ++i ) { auto id = reader.string(); from[id] = reader.u8() != 0; }
	if ( !reader.ok() ) return;
	if ( version == 1 ) enabled = flags & 1;
	run.spent = flags & 2;
	run.spawned = flags & 4;
	run.on = flags & 8;
	run.lastSent = std::move( from );
	++run.generation; run.waiting = false; run.refireAt = -1.0;
	if ( wait >= 0.0f ) ::waitFor( self, *this, wait );
}
