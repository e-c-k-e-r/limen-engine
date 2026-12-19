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

UF_BEHAVIOR_REGISTER_CPP(ext::ButtonBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::ButtonBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::ButtonBehavior::Metadata;
	using State = ext::ButtonBehavior::State;
	using Mode = ext::ButtonBehavior::Mode;
	using Kind = uf::io::Kind;

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	void fire( uf::Object& self, const char* output, size_t activator ) { uf::io::fire( self, output, {}, activator ); }
	void once( uf::Object& self, const uf::stl::string& ref ) { if ( !ref.empty() ) uf::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); }
	// its motion: a Mover of its entity
	bool moves( uf::Object& self ) {
		pod::Behavior mover; mover.type = TYPE(ext::MoverBehavior::Metadata);
		return self.hasBehavior( mover );
	}

	// all the way in: OnIn, and back out after its wait (a momentary one's)
	void in( uf::Object& self, Metadata& m ) {
		auto& run = m.run;
		run.state = State::IN;
		::fire( self, "OnIn", run.activator );
		if ( m.mode != Mode::MOMENTARY || m.wait < 0.0f ) return;
		uf::io::Message back;
		back.input = "PressOut";
		back.parameter = uf::io::Parameter::of( (int32_t) run.generation );
		back.caller = self.getUid();
		back.activator = run.activator;
		run.returnAt = ::now( self ) + m.wait;
		uf::io::input( self, back, m.wait );
	}
	void out( uf::Object& self, Metadata& m ) {
		m.run.state = State::OUT;
		::fire( self, "OnOut", m.run.activator );
		::fire( self, "OnUnpressed", m.run.activator );
	}
	// on its way in or out: its Mover sent, or (none) there at once
	void go( uf::Object& self, Metadata& m, bool inward ) {
		++m.run.generation; m.run.returnAt = -1.0;
		m.run.state = inward ? State::PRESSING : State::RETURNING;
		if ( ::moves( self ) ) { ext::MoverBehavior::toward( self, inward ? 1.0f : 0.0f, m.run.activator ); return; }
		if ( inward ) ::in( self, m ); else ::out( self, m );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization buttonProperties( []{ uf::property::bind<ext::ButtonBehavior::Metadata>( ::changed ); } );
}

void ext::ButtonBehavior::press( uf::Object& self, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	if ( m.locked ) {
		::fire( self, "OnUseLocked", activator );
		::once( self, m.sounds.locked );
		return;
	}
	if ( run.state == State::PRESSING || run.state == State::RETURNING ) return; // (on its way)
	if ( activator ) run.activator = activator;
	if ( run.state == State::OUT ) {
		::fire( self, "OnPressed", run.activator );
		::once( self, m.sounds.press );
		uf::io::signal( self, true, run.activator );
		::go( self, m, true );
		return;
	}
	// in: a toggle comes out at its next press (a momentary one comes out by itself, or stays)
	if ( m.mode != Mode::TOGGLE ) return;
	::fire( self, "OnPressed", run.activator );
	::once( self, m.sounds.press );
	uf::io::signal( self, false, run.activator );
	::go( self, m, false );
}
void ext::ButtonBehavior::pressIn( uf::Object& self, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.state != State::OUT && m.run.state != State::RETURNING ) return;
	if ( activator ) m.run.activator = activator;
	::fire( self, "OnPressed", m.run.activator );
	::go( self, m, true );
}
void ext::ButtonBehavior::pressOut( uf::Object& self, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.state != State::IN && m.run.state != State::PRESSING ) return;
	if ( activator ) m.run.activator = activator;
	::go( self, m, false );
}

void ext::ButtonBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );

	// its Mover's ends are its own: in at open, out at shut
	if ( ::moves( self ) ) {
		auto& mover = this->getComponent<ext::MoverBehavior::Metadata>();
		mover.run.arrived = []( uf::Object& self, ext::MoverBehavior::State state ) {
			auto& m = self.getComponent<Metadata>();
			if ( state == ext::MoverBehavior::State::OPEN && m.run.state == State::PRESSING ) ::in( self, m );
			else if ( state == ext::MoverBehavior::State::SHUT && m.run.state == State::RETURNING ) ::out( self, m );
		};
	}

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	const auto by = []( const uf::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Press", Kind::NONE, "presses it, as a use does", [=]( uf::Entity& e, const uf::io::Message& msg ) { press( e.as<uf::Object>(), by( msg ) ); } );
	in( "PressIn", Kind::NONE, "in, if it is out", [=]( uf::Entity& e, const uf::io::Message& msg ) { pressIn( e.as<uf::Object>(), by( msg ) ); } );
	in( "PressOut", Kind::NONE, "out, if it is in", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		// (its wait's return: one of a press since is dropped)
		if ( msg.caller == e.getUid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.state == State::IN ) pressOut( e.as<uf::Object>(), 0 ); return; }
		pressOut( e.as<uf::Object>(), by( msg ) );
	} );
	in( "Use", Kind::NONE, "a use: presses it, where a use does", [=]( uf::Entity& e, const uf::io::Message& msg ) { if ( meta( e ).use ) press( e.as<uf::Object>(), by( msg ) ); } );
	in( "Lock", Kind::NONE, "a press does nothing but OnUseLocked", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).locked = true; } );
	in( "Unlock", Kind::NONE, "undoes Lock", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); if ( m.locked ) ::once( e.as<uf::Object>(), m.sounds.unlocked ); m.locked = false; } );
	// (Dark's toggles: what their links send them is passed on as well)
	if ( m.mode == Mode::TOGGLE && !uf::description::said( self, "io.signals" ).empty() ) {
		const auto set = []( uf::Entity& e, bool on, size_t activator ) {
			auto& self = e.as<uf::Object>();
			auto& m = self.getComponent<Metadata>();
			if ( activator ) m.run.activator = activator;
			if ( on && ( m.run.state == State::OUT || m.run.state == State::RETURNING ) ) ::go( self, m, true );
			if ( !on && ( m.run.state == State::IN || m.run.state == State::PRESSING ) ) ::go( self, m, false );
			uf::io::signal( self, on, activator );
		};
		in( "TurnOn", Kind::NONE, "in, and passed on", [=]( uf::Entity& e, const uf::io::Message& msg ) { set( e, true, by( msg ) ); } );
		in( "TurnOff", Kind::NONE, "out, and passed on", [=]( uf::Entity& e, const uf::io::Message& msg ) { set( e, false, by( msg ) ); } );
		in( "Toggle", Kind::NONE, "in if it is out, else out, and passed on", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); set( e, m.run.state == State::OUT || m.run.state == State::RETURNING, by( msg ) ); } );
	}
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnPressed", "it is pressed" }, { "OnIn", "it is all the way in" }, { "OnOut", "it is all the way out" }, { "OnUnpressed", "it is out again" },
		{ "OnUseLocked", "it is pressed while locked" }, { "OnDamaged", "it is hurt" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );
}
void ext::ButtonBehavior::tick( uf::Object& self ) {}
void ext::ButtonBehavior::render( uf::Object& self ) {}
void ext::ButtonBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::ButtonBehavior::Metadata::properties() {
	using Self = ext::ButtonBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "button", {
		UF_PROPERTY( mode, "button.mode", "momentary (out after wait) or toggle" ).named( { { "momentary", 0 }, { "toggle", 1 } } ),
		UF_PROPERTY( wait, "button.wait", "seconds pressed; < 0 = stays" ),
		UF_PROPERTY( use, "button.use", "use presses it" ),
		UF_PROPERTY( touch, "button.touch", "player touch presses it" ),
		UF_PROPERTY( damage, "button.damage", "damage presses it" ),
		UF_PROPERTY( locked, "button.locked", "locked (only OnUseLocked)" ),
		UF_PROPERTY( sounds.press, "button.sounds.press", "press sound (file, script:, schema:, tags:)" ),
		UF_PROPERTY( sounds.locked, "button.sounds.locked", "locked press sound" ),
		UF_PROPERTY( sounds.unlocked, "button.sounds.unlocked", "unlocked sound" ),
	} );
	return table;
}
// what a record keeps: nothing while it is out; else where it is and its wait's rest
void ext::ButtonBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( run.state == State::OUT ) return;
	writer.u8( 1 );
	writer.u8( (uint8_t) run.state );
	writer.f32( run.returnAt < 0.0 ? -1.0f : (float) std::max( 0.0, run.returnAt - ::now( self ) ) );
}
void ext::ButtonBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const State state = (State) reader.u8();
	const float back = reader.f32();
	if ( !reader.ok() ) return;
	++run.generation;
	run.state = state;
	if ( state == State::IN && back >= 0.0f ) {
		uf::io::Message message;
		message.input = "PressOut";
		message.parameter = uf::io::Parameter::of( (int32_t) run.generation );
		message.caller = self.getUid();
		run.returnAt = ::now( self ) + back;
		uf::io::input( self, message, back );
	}
}
