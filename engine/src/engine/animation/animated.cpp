#include <limen/engine/animation/animated.h>
#include <limen/engine/description/description.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/init/init.h>
#include <limen/utils/time/time.h>
#include <limen/engine/sound/sound.h>
#include <limen/utils/io/fmt.h>
#include <cinttypes>
#include <cstdio>

#include <algorithm>
#include <limits>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AnimatedBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AnimatedBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AnimatedBehavior::State;
	using Kind = limen::io::Kind;
	enum Changes : uint32_t { SKIN = 1, ANIMATION = 2 };

	// the entity that draws its model's mesh: its own, else the first under it that draws one (a model of its own's node)
	limen::Object* drawerOf( limen::Object& self ) {
		if ( limen::graph::objectOf( &self ) ) return &self;
		for ( auto* child : self.getChildren() ) if ( child ) if ( auto* found = ::drawerOf( child->as<limen::Object>() ) ) return found;
		return nullptr;
	}
	// a mesh of its graph's model by key, or the one whose key ends with it
	limen::stl::string meshOf( limen::Object& drawer, const limen::stl::string& wanted ) {
		limen::Object* root = NULL;
		if ( !limen::graph::nodeOf( drawer, &root ) || !root ) return "";
		const auto& meshes = limen::graph::modelOf( *root ).meshes;
		for ( const auto& key : meshes ) if ( key == wanted ) return key;
		for ( const auto& key : meshes ) if ( key.size() >= wanted.size() && key.compare( key.size() - wanted.size(), wanted.size(), wanted ) == 0 ) return key;
		return "";
	}
	// what ends a clip played once: its end sent to itself as its time comes
	void schedule( limen::Object& self, State& m, float seconds ) {
		limen::io::Message done;
		done.input = "AnimationDone";
		done.parameter = limen::io::Parameter::of( (int32_t) m.run.generation );
		done.caller = self.uid();
		limen::io::input( self, done, std::max( 0.0f, seconds ) );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( property.changes & SKIN ) limen::AnimatedBehavior::setSkin( self, m.skin );
		if ( property.changes & ANIMATION ) limen::AnimatedBehavior::setDefault( self, m.animation );
	}
	static limen::init::Registration animatedProperties( []{ limen::property::bind<limen::AnimatedBehavior::State>( ::changed ); } );
	// a record's clip played once shown again where it was, without its outputs or sounds (its end and its sounds still to come are the
	// record's sends); its model not in yet: as it comes in
	void shown( limen::Object& self, State& m ) {
		if ( m.run.last.empty() || m.run.from < 0.0f ) return;
		const float rate = std::max( 1.0e-3f, m.rate );
		if ( !limen::animator::play( self, m.run.last, m.run.clip.empty() ? limen::stl::string() : m.animation, rate, false, true, std::max( m.run.from, 1.0e-6f ) ) ) return;
		m.run.from = -1.0f;
	}
}

bool limen::AnimatedBehavior::play( limen::Object& self, const limen::stl::string& clip ) {
	auto& m = this->getComponent<State>();
	const float rate = std::max( 1.0e-3f, m.rate );
	if ( !limen::animator::play( self, clip, m.animation, rate, true, true ) ) { LIMEN_MSG_WARNING( "animated: {} has no clip {}", self.name(), clip ); return false; }
	m.run.clip = m.run.last = clip;
	m.run.from = -1.0f;
	++m.run.generation;
	limen::io::fire( self, "OnAnimationBegun", {}, self.uid() );
	::schedule( self, m, limen::animator::length( self, clip ) / rate );
	// its sounds as it comes to them: each by its place in the list, with this generation
	for ( size_t i = 0; i < m.sounds.size(); ++i ) {
		if ( m.sounds[i].clip != clip ) continue;
		limen::io::Message cue;
		cue.input = "AnimationSound";
		cue.parameter = limen::io::Parameter( limen::stl::string( FMT_FORMAT( "{} {}", m.run.generation, i ) ) );
		cue.caller = self.uid();
		limen::io::input( self, cue, std::max( 0.0f, m.sounds[i].seconds / rate ) );
	}
	return true;
}
void limen::AnimatedBehavior::setDefault( limen::Object& self, const limen::stl::string& clip ) {
	auto& m = this->getComponent<State>();
	m.animation = clip;
	// (one played once goes to it as it ends, as Source's AnimThink reads it then: told now, after the clip began, a door opened and told none stays open)
	if ( !m.run.clip.empty() ) { limen::animator::follow( self, clip, true ); return; }
	if ( clip.empty() ) return; // (none: what plays stays)
	m.run.last.clear();
	if ( auto* animator = limen::animator::of( self ) ) { animator->loop = true; animator->hold = false; } // (after one played once, held: this loops)
	limen::animator::animate( self, clip, std::max( 1.0e-3f, m.rate ) );
}
bool limen::AnimatedBehavior::setSkin( limen::Object& self, int32_t skin ) {
	auto& m = this->getComponent<State>();
	m.skin = skin;
	if ( skin < 0 || skin >= (int32_t) m.skins.size() || m.skins[skin].empty() ) return false;
	auto* drawer = ::drawerOf( self );
	if ( !drawer ) return false;
	const auto key = ::meshOf( *drawer, m.skins[skin] );
	if ( key.empty() || !limen::graph::drawWith( *drawer, key ) ) return false;
	m.run.shown = skin;
	return true;
}

void limen::AnimatedBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "SetAnimation", Kind::STRING, "a clip once, then its default", []( limen::Entity& e, const limen::io::Message& msg ) { play( e.as<limen::Object>(), msg.parameter.text ); } );
	in( "SetDefaultAnimation", Kind::STRING, "its default clip, looping (none: a clip played once holds its end)", []( limen::Entity& e, const limen::io::Message& msg ) { setDefault( e.as<limen::Object>(), msg.parameter.text ); } );
	in( "SetPlaybackRate", Kind::FLOAT, "how fast its clips play", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		m.rate = std::max( 0.0f, msg.parameter.number );
		if ( auto* animator = limen::animator::of( e.as<limen::Object>() ) ) animator->speed = m.rate;
	} );
	in( "Skin", Kind::INT, "the skin it is drawn with", []( limen::Entity& e, const limen::io::Message& msg ) { setSkin( e.as<limen::Object>(), msg.parameter.integer ); } );
	in( "AnimationDone", Kind::INT, "(the end of a clip it played once)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller != e.uid() || (uint32_t) msg.parameter.integer != m.run.generation || m.run.clip.empty() ) return; // stale, or not its own
		m.run.clip.clear();
		if ( !m.animation.empty() ) m.run.last.clear(); // (its default plays now)
		limen::io::fire( e.as<limen::Object>(), "OnAnimationDone", {}, e.uid() );
	} );
	in( "AnimationSound", Kind::STRING, "(a clip's sound as it comes to it)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		uint32_t generation = 0; size_t index = 0;
		if ( msg.caller != e.uid() || std::sscanf( msg.parameter.string().c_str(), "%" SCNu32 " %zu", &generation, &index ) != 2 || generation != m.run.generation || index >= m.sounds.size() ) return;
		const auto& sound = m.sounds[index];
		auto& playing = m.run.playing[sound.sound];
		if ( sound.stop ) { limen::sound::stop( e, playing ); playing.clear(); }
		else playing = limen::sound::play( e, sound.sound );
	} );
	// its default as its model comes in: one set before (one made as the game goes) had no animator to go to
	this->addHook( "asset:Parsed.%UID%", [&]( pod::payloads::assetLoad& payload ) {
		auto& m = self.getComponent<State>();
		if ( payload.type != limen::asset::Type::GRAPH ) return;
		if ( m.run.from >= 0.0f ) ::shown( self, m );
		else if ( m.run.clip.empty() && !m.animation.empty() ) setDefault( self, m.animation );
	} );
	limen::io::declare( self, limen::io::Output{ "OnAnimationBegun", Kind::NONE, "a clip played once began" } );
	limen::io::declare( self, limen::io::Output{ "OnAnimationDone", Kind::NONE, "a clip played once ended" } );
	// drawn with its skin from the start, where it is not its model's own (its node's mesh is skin 0's or its importer's pick)
	if ( m.skin > 0 && m.skin < (int32_t) m.skins.size() ) limen::io::atStart( self, []( limen::Entity& e ) { auto& o = e.as<limen::Object>(); setSkin( o, o.getComponent<State>().skin ); } );
}
void limen::AnimatedBehavior::tick( limen::Object& self ) {}
void limen::AnimatedBehavior::render( limen::Object& self ) {}
void limen::AnimatedBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::AnimatedBehavior::State::properties() {
	using Self = limen::AnimatedBehavior::State;
	static const auto table = limen::property::table<Self>( "animated", {
		LIMEN_PROPERTY( animation, "animated.animation", "its default clip, looping; none: a clip played once holds its end" ).effects( ANIMATION ),
		LIMEN_PROPERTY( rate, "animated.rate", "how fast its clips play" ).min( 0 ),
		LIMEN_PROPERTY( skins, "animated.skins", "its skins: meshes of its graph's model, by key or the end of one" ),
		LIMEN_PROPERTY( skin, "animated.skin", "the skin it is drawn with" ).effects( SKIN ),
		LIMEN_PROPERTY( sounds, "animated.sounds", "its clips' sounds: clip, seconds into it, sound, stop" ),
	} );
	return table;
}
const limen::property::Table& limen::AnimatedBehavior::Sound::properties() {
	using Self = limen::AnimatedBehavior::Sound;
	static const auto table = limen::property::table<Self>( "sound", {
		LIMEN_PROPERTY( clip, "clip", "the clip" ),
		LIMEN_PROPERTY( seconds, "seconds", "this far into it" ).min( 0 ),
		LIMEN_PROPERTY( sound, "sound", "the sound (a file, script:, schema:)" ),
		LIMEN_PROPERTY( stop, "stop", "it stops the sound instead" ),
	} );
	return table;
}
// its default and skin are record properties; of a clip played once, which, how far in (its end where it is held) and its generation, so the
// record's sends of its end and sounds still meet it (an elevator's doors a save left open)
void limen::AnimatedBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.last.empty() ) return;
	float at = std::numeric_limits<float>::max();
	if ( !run.clip.empty() ) {
		const auto* animator = limen::animator::of( self );
		at = animator && !animator->sequence.empty() && animator->timed == animator->sequence.front() ? animator->time : 0.0f;
	}
	writer.u8( 1 );
	writer.string( run.last );
	writer.u8( run.clip.empty() ? 0 : 1 );
	writer.f32( at );
	writer.u32( run.generation );
}
void limen::AnimatedBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const auto last = reader.string();
	const bool playing = reader.u8() != 0;
	const float at = reader.f32();
	const uint32_t generation = reader.u32();
	if ( !reader.ok() || last.empty() ) return;
	run.last = last;
	run.clip = playing ? last : limen::stl::string();
	run.from = std::max( 0.0f, at );
	run.generation = generation;
	::shown( self, *this );
}
