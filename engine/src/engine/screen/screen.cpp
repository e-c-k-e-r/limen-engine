#include "behavior.h"
#include "../player/camera/behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/gui/gui.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ShakeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ShakeBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::FadeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FadeBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::HintBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::HintBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Kind = limen::io::Kind;
	void changed( limen::Entity&, const limen::property::Property& ) {}
	static limen::init::Registration screenProperties( []{
		limen::property::bind<limen::ShakeBehavior::State>( ::changed );
		limen::property::bind<limen::FadeBehavior::State>( ::changed );
		limen::property::bind<limen::HintBehavior::State>( ::changed );
	} );
	// the player, where its view is shaken
	void shake( limen::Object& self, const limen::ShakeBehavior::State& m, float amplitude ) {
		if ( limen::scene::scenes.empty() ) return;
		auto& player = limen::scene::current().getController();
		if ( !m.everywhere ) {
			const auto at = limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position;
			const auto there = limen::transform::flatten( player.getComponent<pod::Transform<>>() ).position;
			if ( limen::vector::norm( there - at ) > m.radius ) return;
		}
		limen::PlayerCameraBehavior::shake( player, amplitude, m.frequency, m.duration );
	}
}

void limen::ShakeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	limen::io::declare( self, limen::io::Input{ "StartShake", Kind::NONE, "the view is shaken", [=]( limen::Entity& e, const limen::io::Message& ) { ::shake( e.as<limen::Object>(), meta( e ), meta( e ).amplitude ); } } );
	limen::io::declare( self, limen::io::Input{ "StopShake", Kind::NONE, "it is still", [=]( limen::Entity& e, const limen::io::Message& ) { ::shake( e.as<limen::Object>(), meta( e ), 0.0f ); } } );
	limen::io::declare( self, limen::io::Input{ "Amplitude", Kind::FLOAT, "how much (metres)", [=]( limen::Entity& e, const limen::io::Message& msg ) { meta( e ).amplitude = std::max( 0.0f, msg.parameter.number ); } } );
	limen::io::declare( self, limen::io::Input{ "Frequency", Kind::FLOAT, "how often", [=]( limen::Entity& e, const limen::io::Message& msg ) { meta( e ).frequency = std::max( 0.0f, msg.parameter.number ); } } );
}
void limen::ShakeBehavior::tick( limen::Object& self ) {}
void limen::ShakeBehavior::render( limen::Object& self ) {}
void limen::ShakeBehavior::destroy( limen::Object& self ) {}

void limen::FadeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	limen::io::declare( self, limen::io::Input{ "Fade", Kind::NONE, "the screen fades as it says", [=]( limen::Entity& e, const limen::io::Message& ) {
		const auto& m = meta( e );
		limen::gui::fade( m.color, m.duration, m.hold, m.in, m.stays );
		limen::io::fire( e, "OnBeginFade", {}, e.uid() );
	} } );
	limen::io::declare( self, limen::io::Input{ "FadeReverse", Kind::NONE, "the screen fades the other way", [=]( limen::Entity& e, const limen::io::Message& ) {
		const auto& m = meta( e );
		limen::gui::fade( m.color, m.duration, m.hold, !m.in, m.stays );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnBeginFade", Kind::NONE, "a fade began" } );
}
void limen::FadeBehavior::tick( limen::Object& self ) {}
void limen::FadeBehavior::render( limen::Object& self ) {}
void limen::FadeBehavior::destroy( limen::Object& self ) {}

void limen::HintBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "ShowHudHint", Kind::NONE, "its hint is shown", []( limen::Entity& e, const limen::io::Message& ) { const auto& m = e.getComponent<State>(); limen::gui::hint( m.text, m.seconds ); } } );
	limen::io::declare( self, limen::io::Input{ "HideHudHint", Kind::NONE, "a hint shown is hidden", []( limen::Entity& e, const limen::io::Message& ) { limen::gui::hint( "" ); } } );
}
void limen::HintBehavior::tick( limen::Object& self ) {}
void limen::HintBehavior::render( limen::Object& self ) {}
void limen::HintBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ShakeBehavior::State::properties() {
	using Self = limen::ShakeBehavior::State;
	static const auto table = limen::property::table<Self>( "shake", {
		LIMEN_PROPERTY( amplitude, "shake.amplitude", "how much: metres at most" ).min( 0 ),
		LIMEN_PROPERTY( frequency, "shake.frequency", "new aims a second" ).min( 0 ),
		LIMEN_PROPERTY( duration, "shake.duration", "seconds" ).min( 0 ),
		LIMEN_PROPERTY( radius, "shake.radius", "metres from it the player is shaken in" ).min( 0 ),
		LIMEN_PROPERTY( everywhere, "shake.everywhere", "the player is shaken wherever it is" ),
	} );
	return table;
}
const limen::property::Table& limen::FadeBehavior::State::properties() {
	using Self = limen::FadeBehavior::State;
	static const auto table = limen::property::table<Self>( "fade", {
		LIMEN_PROPERTY( color, "fade.color", "its colour, and how much it covers" ),
		LIMEN_PROPERTY( duration, "fade.duration", "seconds to it (or from it)" ).min( 0 ),
		LIMEN_PROPERTY( hold, "fade.hold", "seconds held" ).min( 0 ),
		LIMEN_PROPERTY( in, "fade.in", "from its colour to nothing, held first" ),
		LIMEN_PROPERTY( stays, "fade.stays", "kept faded until one fades in" ),
	} );
	return table;
}
const limen::property::Table& limen::HintBehavior::State::properties() {
	using Self = limen::HintBehavior::State;
	static const auto table = limen::property::table<Self>( "hint", {
		LIMEN_PROPERTY( text, "hint.text", "its words (%+use%: the key bound to the action)" ),
		LIMEN_PROPERTY( seconds, "hint.seconds", "how long it is shown; 0: until hidden" ).min( 0 ),
	} );
	return table;
}
void limen::ShakeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::ShakeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
void limen::FadeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FadeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
void limen::HintBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::HintBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
