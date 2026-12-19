#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::RelayBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RelayBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::RelayBehavior::Metadata;
	using Pass = ext::RelayBehavior::Pass;
	using Require = ext::RelayBehavior::Require;
	using Refire = ext::RelayBehavior::Refire;
	using Kind = uf::io::Kind;

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	// an output after a delay (a broadcast of no message delivers what each link names, as a fire does)
	void fire( uf::Object& self, const char* output, size_t activator, float delay ) { uf::io::broadcast( self, { output }, "", {}, activator, delay ); }
	// along its signal relations, after a delay
	void along( uf::Object& self, const char* message, size_t activator, float delay ) {
		if ( !self.hasComponent<uf::io::Links>() ) return;
		const auto relations = self.getComponent<uf::io::Links>().signals; // (a copy: what it is sent along may change them)
		if ( !relations.empty() ) uf::io::broadcast( self, relations, message, {}, activator, delay );
	}
	// how long until it may pass again: its outputs' longest delay, past its own
	float longest( uf::Object& self, const Metadata& m ) {
		float most = 0.0f;
		for ( const auto* link : uf::io::linksOf( self, "OnTrigger" ) ) most = std::max( most, link->delay );
		return most + std::max( 0.0f, m.delay );
	}
	// its quest bit, where it requires one
	bool holds( uf::Object& self, const Metadata& m ) {
		if ( m.require != Require::QUEST && m.require != Require::NOT_QUEST ) return true;
		auto* state = uf::io::stateOf( self );
		const bool set = state && !m.quest.empty() && uf::io::quest( *state, m.quest ) != 0;
		return m.require == Require::QUEST ? set : !set;
	}
	// what one that links to it said, kept by its ID (require all): it passes on when each says on, off when that stops (those it knows of: its links' sources,
	// away ones too, and what has said)
	void said( uf::Object& self, Metadata& m, const uf::io::Message& msg, bool on ) {
		auto& run = m.run;
		run.said[msg.from] = on;
		bool all = true;
		for ( const auto& [ from, was ] : run.said ) all = all && was;
		if ( all && self.hasComponent<uf::io::Links>() ) {
			const auto relations = self.getComponent<uf::io::Links>().signals;
			for ( const auto& relation : relations ) for ( const auto& in : uf::io::incoming( self, relation ) ) {
				auto it = run.said.find( in.from );
				if ( it == run.said.end() || !it->second ) { all = false; break; }
			}
		}
		if ( all == run.on ) return;
		run.on = all;
		ext::RelayBehavior::pass( self, all ? Pass::ON : Pass::OFF, msg.activator );
	}
	// it may pass again after its last output (Source's EnableRefire, sent to itself)
	void waitFor( uf::Object& self, Metadata& m, float wait ) {
		auto& run = m.run;
		++run.generation;
		run.waiting = true;
		run.refireAt = ::now( self ) + wait;
		uf::io::Message back;
		back.input = "EnableRefire";
		back.parameter = uf::io::Parameter::of( (int32_t) run.generation );
		back.caller = self.getUid();
		uf::io::input( self, back, wait );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization relayProperties( []{ uf::property::bind<ext::RelayBehavior::Metadata>( ::changed ); } );
}

bool ext::RelayBehavior::pass( uf::Object& self, Pass kind, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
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

void ext::RelayBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	auto& links = uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "Trigger", Kind::NONE, "passes it on (OnTrigger), where it is enabled and not waiting to", []( uf::Entity& e, const uf::io::Message& msg ) { pass( e.as<uf::Object>(), Pass::ON, msg.activator ); } );
	in( "Enable", Kind::NONE, "it passes what it is told on", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).enabled = true; } );
	in( "Disable", Kind::NONE, "it passes nothing on", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).enabled = false; } );
	in( "Toggle", Kind::NONE, "enabled if it is not, else disabled (where it forwards: passed on)", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( !m.forward ) { m.enabled = !m.enabled; return; }
		if ( m.require != Require::ALL ) pass( e.as<uf::Object>(), Pass::TOGGLE, msg.activator );
	} );
	in( "EnableRefire", Kind::NONE, "it may pass again before its last output is out", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller == e.getUid() && msg.parameter.kind == Kind::INT && (uint32_t) msg.parameter.integer != m.run.generation ) return; // (one of a pass before)
		m.run.waiting = false; m.run.refireAt = -1.0;
	} );
	in( "CancelPending", Kind::NONE, "what it sent that waits is not delivered, and it may pass again", [=]( uf::Entity& e, const uf::io::Message& ) {
		auto& m = meta( e );
		uf::io::cancel( e );
		++m.run.generation; m.run.waiting = false; m.run.refireAt = -1.0;
	} );
	// (Dark's: what its links send it)
	if ( !links.signals.empty() ) {
		const auto turned = [=]( uf::Entity& e, const uf::io::Message& msg, bool on ) {
			auto& m = meta( e );
			if ( m.require == Require::ALL ) ::said( e.as<uf::Object>(), m, msg, on );
			else pass( e.as<uf::Object>(), on ? Pass::ON : Pass::OFF, msg.activator );
		};
		in( "TurnOn", Kind::NONE, "passed on as on (inverted: off)", [=]( uf::Entity& e, const uf::io::Message& msg ) { turned( e, msg, true ); } );
		in( "TurnOff", Kind::NONE, "passed on as off (inverted: on)", [=]( uf::Entity& e, const uf::io::Message& msg ) { turned( e, msg, false ); } );
	}
	uf::io::declare( self, uf::io::Output{ "OnTrigger", Kind::NONE, "it passes something on" } );
	uf::io::declare( self, uf::io::Output{ "OnSpawn", Kind::NONE, "its scene has started" } );

	// OnSpawn at its scene's start, where something is linked to it (once: kept in its record)
	if ( !uf::io::linksOf( self, "OnSpawn" ).empty() && !m.run.spawned ) uf::io::atStart( self, []( uf::Entity& e ) {
		auto& m = e.getComponent<Metadata>();
		if ( m.run.spawned ) return;
		m.run.spawned = true;
		::fire( e.as<uf::Object>(), "OnSpawn", 0, 0.0f );
		if ( m.once ) m.run.spent = true;
	} );
}
void ext::RelayBehavior::tick( uf::Object& self ) {}
void ext::RelayBehavior::render( uf::Object& self ) {}
void ext::RelayBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::RelayBehavior::Metadata::properties() {
	using Self = ext::RelayBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "relay", {
		UF_PROPERTY( enabled, "relay.enabled", "passes inputs on" ),
		UF_PROPERTY( once, "relay.once", "pass once only" ),
		UF_PROPERTY( refire, "relay.refire", "wait: not until its longest delay passes; fast: at once" ).named( { { "wait", 0 }, { "fast", 1 } } ),
		UF_PROPERTY( delay, "relay.delay", "delay, seconds (plus each link's)" ).min( 0 ),
		UF_PROPERTY( invert, "relay.invert", "swap on and off" ),
		UF_PROPERTY( require, "relay.require", "pass if: all (every input on), quest (bit set), notQuest" ).named( { { "none", 0 }, { "all", 1 }, { "quest", 2 }, { "notQuest", 3 } } ),
		UF_PROPERTY( quest, "relay.quest", "quest bit to check" ),
		UF_PROPERTY( forward, "relay.forward", "pass Toggle on, not toggle itself" ),
	} );
	return table;
}
// what a record keeps of it besides its properties (whether it passes on): whether it is spent, what it waits to do, what it was told
void ext::RelayBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !run.spent && !run.spawned && !run.waiting && run.said.empty() ) return;
	writer.u8( 2 );
	writer.u8( ( run.spent ? 2 : 0 ) | ( run.spawned ? 4 : 0 ) | ( run.on ? 8 : 0 ) );
	writer.f32( run.waiting ? (float) std::max( 0.0, run.refireAt - ::now( self ) ) : -1.0f );
	writer.varint( run.said.size() );
	for ( const auto& [ from, on ] : run.said ) { writer.string( from ); writer.u8( on ); }
}
void ext::RelayBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t version = reader.u8(); // (1: whether it passed on, with the rest)
	if ( version != 1 && version != 2 ) return;
	const uint8_t flags = reader.u8();
	const float wait = reader.f32();
	uf::stl::unordered_map<uf::stl::string, bool> from;
	const uint64_t count = reader.varint();
	for ( uint64_t i = 0; i < count && reader.ok(); ++i ) { auto id = reader.string(); from[id] = reader.u8() != 0; }
	if ( !reader.ok() ) return;
	if ( version == 1 ) enabled = flags & 1;
	run.spent = flags & 2;
	run.spawned = flags & 4;
	run.on = flags & 8;
	run.said = std::move( from );
	++run.generation; run.waiting = false; run.refireAt = -1.0;
	if ( wait >= 0.0f ) ::waitFor( self, *this, wait );
}
