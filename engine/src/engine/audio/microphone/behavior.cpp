#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <mutex>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::MicrophoneBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MicrophoneBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::MicrophoneBehavior::State;
	using Kind = limen::io::Kind;
	limen::stl::vector<limen::Object*> microphones;
	// the one named, in its scene (none: nothing)
	limen::Entity* named( limen::Object& self, const limen::stl::string& name ) {
		if ( name.empty() ) return nullptr;
		auto* state = limen::io::stateOf( self );
		if ( !state ) return nullptr;
		const auto found = limen::io::targets( *state, name, &self );
		return found.empty() ? nullptr : found.front();
	}
	pod::Vector3f placeOf( limen::Entity& e ) { return e.hasComponent<pod::Transform<>>() ? limen::transform::flatten( e.getComponent<pod::Transform<>>() ).position : pod::Vector3f{}; }
	// a sound played at a place: each microphone on whose place it is within its range plays it again at its speaker (not one it played itself)
	bool relaying = false;
	void heard( const pod::Vector3f& at, const limen::sound::Wave& wave ) {
		if ( relaying ) return;
		relaying = true;
		for ( auto* mic : ::microphones ) {
			const auto& m = mic->getComponent<State>();
			if ( !m.on ) continue;
			auto* listening = ::named( *mic, m.target );
			const auto from = ::placeOf( listening ? *listening : *mic );
			if ( limen::vector::norm( at - from ) > m.range ) continue;
			auto* speaker = ::named( *mic, m.speaker );
			if ( !speaker ) continue;
			auto again = wave;
			again.volume *= m.gain;
			limen::sound::playAt( ::placeOf( *speaker ), again );
		}
		relaying = false;
	}
	static limen::init::Registration microphoneProperties( []{ limen::property::bind<State>(); } );
	static limen::init::Registration microphoneHearing( []{ limen::sound::listener( ::heard ); }, []{ limen::sound::listener( nullptr ); } );
}

void limen::MicrophoneBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "it hears", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().on = true; } } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "it hears nothing", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().on = false; } } );
	limen::io::declare( self, limen::io::Input{ "SetSpeakerName", Kind::STRING, "where it is heard again", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().speaker = msg.parameter.text; } } );
	::microphones.emplace_back( &self );
}
void limen::MicrophoneBehavior::tick( limen::Object& self ) {}
void limen::MicrophoneBehavior::render( limen::Object& self ) {}
void limen::MicrophoneBehavior::destroy( limen::Object& self ) {
	::microphones.erase( std::remove( ::microphones.begin(), ::microphones.end(), &self ), ::microphones.end() );
}
#undef this

const limen::property::Table& limen::MicrophoneBehavior::State::properties() {
	using Self = limen::MicrophoneBehavior::State;
	static const auto table = limen::property::table<Self>( "microphone", {
		LIMEN_PROPERTY( target, "microphone.target", "where it listens, by name; none: where it is" ),
		LIMEN_PROPERTY( speaker, "microphone.speaker", "where it is heard again, by name" ),
		LIMEN_PROPERTY( range, "microphone.range", "how far from there it hears (m)" ).min( 0 ),
		LIMEN_PROPERTY( gain, "microphone.gain", "how much louder it plays what it hears" ).min( 0 ),
		LIMEN_PROPERTY( on, "microphone.on", "it hears" ),
	} );
	return table;
}
void limen::MicrophoneBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::MicrophoneBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
