#include "exposure.h"
#include "../scene/ext_behavior.h"

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ExposureControlBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ExposureControlBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ExposureControlBehavior::State;
	using Kind = limen::io::Kind;
	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	limen::ExtSceneBehavior::State* sceneOf() {
		if ( limen::scene::scenes.empty() ) return nullptr;
		auto& scene = limen::scene::current();
		return scene.hasComponent<limen::ExtSceneBehavior::State>() ? &scene.getComponent<limen::ExtSceneBehavior::State>() : nullptr;
	}
	// the scene's own range and rate, before the first change (UseDefaultAutoExposure goes back to them)
	void keep( State& m, const limen::ExtSceneBehavior::State& scene ) {
		if ( m.run.kept ) return;
		m.run = { .kept = true, .min = scene.light.adaptation.min, .max = scene.light.adaptation.max, .rate = scene.light.adaptation.rate };
	}
}

void limen::ExposureControlBehavior::blend( limen::Object& self, float to, float seconds ) {
	auto& m = this->getComponent<State>();
	auto* scene = ::sceneOf();
	if ( !scene ) return;
	const float held = scene->light.adaptation.hold;
	m.run.from = held >= 0.0f ? held : 1.0f;
	m.run.to = std::max( 0.0f, to );
	m.run.start = ::now( self );
	m.run.end = m.run.start + std::max( 0.0f, seconds );
	scene->light.adaptation.hold = m.run.from;
	self.wake();
}

void limen::ExposureControlBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	// a change to the scene's adaptation, its own kept first
	const auto adapt = []( limen::Entity& e, auto&& change ) {
		auto* scene = ::sceneOf();
		if ( !scene ) return;
		::keep( e.getComponent<State>(), *scene );
		change( scene->light.adaptation );
	};
	in( "SetAutoExposureMin", Kind::FLOAT, "the least exposure it adapts to", [=]( limen::Entity& e, const limen::io::Message& msg ) { adapt( e, [&]( auto& a ) { a.min = std::max( 0.0f, msg.parameter.number ); } ); } );
	in( "SetAutoExposureMax", Kind::FLOAT, "the most exposure it adapts to", [=]( limen::Entity& e, const limen::io::Message& msg ) { adapt( e, [&]( auto& a ) { a.max = std::max( 0.0f, msg.parameter.number ); } ); } );
	in( "SetTonemapRate", Kind::FLOAT, "how fast it adapts", [=]( limen::Entity& e, const limen::io::Message& msg ) { adapt( e, [&]( auto& a ) { a.rate = std::max( 0.0f, msg.parameter.number ); } ); } );
	in( "UseDefaultAutoExposure", Kind::NONE, "the scene's own least and most exposure again", [=]( limen::Entity& e, const limen::io::Message& ) {
		const auto& m = e.getComponent<State>();
		if ( m.run.kept ) adapt( e, [&]( auto& a ) { a.min = m.run.min; a.max = m.run.max; } );
	} );
	in( "BlendTonemapScale", Kind::STRING, "\"<exposure> <seconds>\": held, blended to from what is held, then let go", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		const auto words = limen::string::split( limen::string::trim( msg.parameter.text ), " " );
		if ( words.empty() || words[0].empty() ) return;
		blend( e.as<limen::Object>(), (float) std::atof( words[0].c_str() ), words.size() > 1 ? (float) std::atof( words[1].c_str() ) : 0.0f );
	} );
	in( "SetTonemapScale", Kind::FLOAT, "the exposure now (adapted from there)", [=]( limen::Entity& e, const limen::io::Message& msg ) { blend( e.as<limen::Object>(), msg.parameter.number, 0.0f ); } );
	in( "SetBloomScale", Kind::FLOAT, "the bloom's strength", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		if ( auto* scene = ::sceneOf() ) { scene->bloom.scale = std::max( 0.0f, msg.parameter.number ); scene->bloom.outOfDate = true; }
	} );
}
void limen::ExposureControlBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	auto* scene = ::sceneOf();
	if ( m.run.end < 0.0 || !scene ) { this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	const double at = ::now( self );
	// held a frame at its end at least (a frame's exposure is the one held when it is drawn), then let go
	if ( at >= m.run.end && scene->light.adaptation.hold == m.run.to ) { scene->light.adaptation.hold = -1.0f; m.run.end = -1.0; this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	const float t = m.run.end > m.run.start ? (float) std::clamp( ( at - m.run.start ) / ( m.run.end - m.run.start ), 0.0, 1.0 ) : 1.0f;
	scene->light.adaptation.hold = m.run.from + ( m.run.to - m.run.from ) * t;
}
static limen::init::Registration ExposureControlBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ExposureControlBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::ExposureControlBehavior::render( limen::Object& self ) {}
void limen::ExposureControlBehavior::destroy( limen::Object& self ) {
	// a blend it leaves is let go
	auto& m = this->getComponent<State>();
	if ( m.run.end >= 0.0 ) if ( auto* scene = ::sceneOf() ) scene->light.adaptation.hold = -1.0f;
}
#undef this

const limen::property::Table& limen::ExposureControlBehavior::State::properties() {
	static const auto table = limen::property::table<limen::ExposureControlBehavior::State>( "exposureControl", {} );
	return table;
}
// nothing of its own: what it changed is the scene's
void limen::ExposureControlBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::ExposureControlBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
