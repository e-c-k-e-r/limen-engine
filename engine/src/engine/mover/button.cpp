#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ButtonBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ButtonBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ButtonBehavior::State;
	using Phase = limen::ButtonBehavior::Phase;
	using Mode = limen::ButtonBehavior::Mode;
	using Kind = limen::io::Kind;

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	void fire( limen::Object& self, const char* output, size_t activator ) { limen::io::fire( self, output, {}, activator ); }
	void once( limen::Object& self, const limen::stl::string& ref ) { if ( !ref.empty() ) limen::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); }
	// moved by a Mover on its entity
	bool moves( limen::Object& self ) {
		pod::Behavior mover; mover.type = TYPE(limen::MoverBehavior::State);
		return self.hasBehavior( mover );
	}

	// fully in: OnIn; a momentary one returns after its wait
	void in( limen::Object& self, State& m ) {
		auto& run = m.run;
		run.state = Phase::IN;
		::fire( self, "OnIn", run.activator );
		if ( m.mode != Mode::MOMENTARY || m.wait < 0.0f ) return;
		limen::io::Message back;
		back.input = "PressOut";
		back.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		back.caller = self.uid();
		back.activator = run.activator;
		run.returnAt = ::now( self ) + m.wait;
		limen::io::input( self, back, m.wait );
	}
	void out( limen::Object& self, State& m ) {
		m.run.state = Phase::OUT;
		::fire( self, "OnOut", m.run.activator );
		::fire( self, "OnUnpressed", m.run.activator );
	}
	// sends its Mover, or arrives at once without one
	void go( limen::Object& self, State& m, bool inward ) {
		++m.run.generation; m.run.returnAt = -1.0;
		m.run.state = inward ? Phase::PRESSING : Phase::RETURNING;
		if ( ::moves( self ) ) { limen::MoverBehavior::toward( self, inward ? 1.0f : 0.0f, m.run.activator ); return; }
		if ( inward ) ::in( self, m ); else ::out( self, m );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization buttonProperties( []{ limen::property::bind<limen::ButtonBehavior::State>( ::changed ); } );
}

void limen::ButtonBehavior::press( limen::Object& self, size_t activator ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( m.locked ) {
		::fire( self, "OnUseLocked", activator );
		::once( self, m.sounds.locked );
		return;
	}
	if ( run.state == Phase::PRESSING || run.state == Phase::RETURNING ) return; // moving
	if ( activator ) run.activator = activator;
	if ( run.state == Phase::OUT ) {
		::fire( self, "OnPressed", run.activator );
		::once( self, m.sounds.press );
		limen::io::signal( self, true, run.activator );
		::go( self, m, true );
		return;
	}
	// in: only a toggle comes out on a press; a momentary one returns by itself or stays
	if ( m.mode != Mode::TOGGLE ) return;
	::fire( self, "OnPressed", run.activator );
	::once( self, m.sounds.press );
	limen::io::signal( self, false, run.activator );
	::go( self, m, false );
}
void limen::ButtonBehavior::pressIn( limen::Object& self, size_t activator ) {
	auto& m = this->getComponent<State>();
	if ( m.run.state != Phase::OUT && m.run.state != Phase::RETURNING ) return;
	if ( activator ) m.run.activator = activator;
	::fire( self, "OnPressed", m.run.activator );
	::go( self, m, true );
}
void limen::ButtonBehavior::pressOut( limen::Object& self, size_t activator ) {
	auto& m = this->getComponent<State>();
	if ( m.run.state != Phase::IN && m.run.state != Phase::PRESSING ) return;
	if ( activator ) m.run.activator = activator;
	::go( self, m, false );
}

void limen::ButtonBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );

	// its Mover's ends: in at open, out at shut
	if ( ::moves( self ) ) {
		auto& mover = this->getComponent<limen::MoverBehavior::State>();
		mover.run.arrived = []( limen::Object& self, limen::MoverBehavior::Phase state ) {
			auto& m = self.getComponent<State>();
			if ( state == limen::MoverBehavior::Phase::OPEN && m.run.state == Phase::PRESSING ) ::in( self, m );
			else if ( state == limen::MoverBehavior::Phase::SHUT && m.run.state == Phase::RETURNING ) ::out( self, m );
		};
	}

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	const auto by = []( const limen::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Press", Kind::NONE, "presses it, as a use does", [=]( limen::Entity& e, const limen::io::Message& msg ) { press( e.as<limen::Object>(), by( msg ) ); } );
	in( "PressIn", Kind::NONE, "in, if it is out", [=]( limen::Entity& e, const limen::io::Message& msg ) { pressIn( e.as<limen::Object>(), by( msg ) ); } );
	in( "PressOut", Kind::NONE, "out, if it is in", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		// its own wait's return; stale after another press
		if ( msg.caller == e.uid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.state == Phase::IN ) pressOut( e.as<limen::Object>(), 0 ); return; }
		pressOut( e.as<limen::Object>(), by( msg ) );
	} );
	in( "Use", Kind::NONE, "a use: presses it, where a use does", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( meta( e ).use ) press( e.as<limen::Object>(), by( msg ) ); } );
	in( "Lock", Kind::NONE, "a press does nothing but OnUseLocked", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).locked = true; } );
	in( "Unlock", Kind::NONE, "undoes Lock", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); if ( m.locked ) ::once( e.as<limen::Object>(), m.sounds.unlocked ); m.locked = false; } );
	// dark's toggles pass link signals on too
	if ( m.mode == Mode::TOGGLE && limen::description::sets( self, "io.signals" ) ) {
		const auto set = []( limen::Entity& e, bool on, size_t activator ) {
			auto& self = e.as<limen::Object>();
			auto& m = self.getComponent<State>();
			if ( activator ) m.run.activator = activator;
			if ( on && ( m.run.state == Phase::OUT || m.run.state == Phase::RETURNING ) ) ::go( self, m, true );
			if ( !on && ( m.run.state == Phase::IN || m.run.state == Phase::PRESSING ) ) ::go( self, m, false );
			limen::io::signal( self, on, activator );
		};
		in( "TurnOn", Kind::NONE, "in, and passed on", [=]( limen::Entity& e, const limen::io::Message& msg ) { set( e, true, by( msg ) ); } );
		in( "TurnOff", Kind::NONE, "out, and passed on", [=]( limen::Entity& e, const limen::io::Message& msg ) { set( e, false, by( msg ) ); } );
		in( "Toggle", Kind::NONE, "in if it is out, else out, and passed on", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); set( e, m.run.state == Phase::OUT || m.run.state == Phase::RETURNING, by( msg ) ); } );
	}
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnPressed", "it is pressed" }, { "OnIn", "it is all the way in" }, { "OnOut", "it is all the way out" }, { "OnUnpressed", "it is out again" },
		{ "OnUseLocked", "it is pressed while locked" }, { "OnDamaged", "it is hurt" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
}
void limen::ButtonBehavior::tick( limen::Object& self ) {}
void limen::ButtonBehavior::render( limen::Object& self ) {}
void limen::ButtonBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ButtonBehavior::State::properties() {
	using Self = limen::ButtonBehavior::State;
	static const auto table = limen::property::table<Self>( "button", {
		LIMEN_PROPERTY( mode, "button.mode", "momentary (out after wait) or toggle" ).named( { { "momentary", 0 }, { "toggle", 1 } } ),
		LIMEN_PROPERTY( wait, "button.wait", "seconds pressed; < 0 = stays" ),
		LIMEN_PROPERTY( use, "button.use", "use presses it" ),
		LIMEN_PROPERTY( touch, "button.touch", "player touch presses it" ),
		LIMEN_PROPERTY( damage, "button.damage", "damage presses it" ),
		LIMEN_PROPERTY( locked, "button.locked", "locked (only OnUseLocked)" ),
		LIMEN_PROPERTY( sounds.press, "button.sounds.press", "press sound (file, script:, schema:, tags:)" ).file(),
		LIMEN_PROPERTY( sounds.locked, "button.sounds.locked", "locked press sound" ).file(),
		LIMEN_PROPERTY( sounds.unlocked, "button.sounds.unlocked", "unlocked sound" ).file(),
	} );
	return table;
}
// nothing recorded while out; else its state and wait left
void limen::ButtonBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.state == Phase::OUT ) return;
	writer.u8( 1 );
	writer.u8( (uint8_t) run.state );
	writer.f32( run.returnAt < 0.0 ? -1.0f : (float) std::max( 0.0, run.returnAt - ::now( self ) ) );
}
void limen::ButtonBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const Phase state = (Phase) reader.u8();
	const float back = reader.f32();
	if ( !reader.ok() ) return;
	++run.generation;
	run.state = state;
	if ( state == Phase::IN && back >= 0.0f ) {
		limen::io::Message message;
		message.input = "PressOut";
		message.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		message.caller = self.uid();
		run.returnAt = ::now( self ) + back;
		limen::io::input( self, message, back );
	}
}
