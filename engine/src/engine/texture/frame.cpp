#include "frame.h"
#include <limen/engine/description/description.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <cmath>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TextureFrameBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TextureFrameBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TextureFrameBehavior::State;
	using Kind = limen::io::Kind;
	static limen::init::Registration textureFrameProperties( []{ limen::property::bind<limen::TextureFrameBehavior::State>(); } );
	double now() { return limen::time::simulation::current; }
	// its scene's animations, locked; f is given them
	template<typename F> void withAnimations( limen::Object& self, F&& f ) {
		auto& scene = self.getRootParent<limen::Object>();
		if ( !scene.hasComponent<limen::graph::TextureAnimations>() || !scene.hasComponent<limen::graph::Resources>() ) return;
		auto& resources = scene.getComponent<limen::graph::Resources>();
		std::lock_guard<std::mutex> lock( *resources.mutex );
		f( scene.getComponent<limen::graph::TextureAnimations>() );
	}
	void apply( limen::Object& self, float frame ) {
		const auto& m = self.getComponent<State>();
		::withAnimations( self, [&]( limen::graph::TextureAnimations& animations ) { for ( const auto& texture : m.textures ) limen::graph::holdFrame( animations, texture, (int32_t) std::max( 0.0f, std::floor( frame ) ) ); } );
	}
	// the frames its first texture has, 0 none
	size_t framesOf( limen::Object& self ) {
		size_t frames = 0;
		const auto& m = self.getComponent<State>();
		::withAnimations( self, [&]( limen::graph::TextureAnimations& animations ) { for ( const auto& texture : m.textures ) if ( !frames ) frames = limen::graph::framesOf( animations, texture ); } );
		return frames;
	}
	// "a b c d" as up to four numbers
	limen::stl::vector<float> numbers( const limen::stl::string& text ) {
		limen::stl::vector<float> out;
		for ( const auto& word : limen::string::split( limen::string::trim( text ), " " ) ) if ( !word.empty() ) out.emplace_back( (float) std::atof( word.c_str() ) );
		return out;
	}
	void runFrom( limen::Object& self, float from, float to, float seconds, bool loop, bool stepped ) {
		auto& m = self.getComponent<State>();
		m.run.from = from; m.run.to = to; m.run.start = ::now(); m.run.seconds = std::max( 0.0f, seconds ); m.run.loop = loop; m.run.stepped = stepped;
		m.run.running = true;
		self.wake();
	}
}

float limen::TextureFrameBehavior::frameAt( const State& m, double at ) {
	if ( !m.run.running ) return m.run.frame;
	if ( !( m.run.seconds > 0.0f ) ) return m.run.to;
	double t = ( at - m.run.start ) / m.run.seconds;
	if ( m.run.loop ) t -= std::floor( t );
	else t = std::min( t, 1.0 );
	if ( m.run.stepped ) {
		// whole frames, each as long: from..to inclusive
		const float count = std::fabs( m.run.to - m.run.from ) + 1.0f;
		const float step = std::min( count - 1.0f, std::floor( (float) t * count ) );
		return m.run.from + ( m.run.to >= m.run.from ? step : -step );
	}
	return m.run.from + ( m.run.to - m.run.from ) * (float) t;
}
void limen::TextureFrameBehavior::show( limen::Object& self, float frame ) {
	auto& m = this->getComponent<State>();
	m.run.running = false;
	m.run.frame = frame;
	::apply( self, frame );
}

void limen::TextureFrameBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "SetTextureIndex", Kind::INT, "its textures at this frame", []( limen::Entity& e, const limen::io::Message& msg ) { show( e.as<limen::Object>(), (float) msg.parameter.integer ); } );
	in( "IncrementTextureIndex", Kind::NONE, "one frame on (past the last: the first if it wraps, else the last)", []( limen::Entity& e, const limen::io::Message& ) {
		auto& self = e.as<limen::Object>();
		const auto& m = self.getComponent<State>();
		const size_t frames = ::framesOf( self );
		float next = std::max( 0.0f, frameAt( m, ::now() ) ) + 1.0f;
		if ( frames > 0 && next >= (float) frames ) next = m.wrap ? 0.0f : (float) ( frames - 1 );
		show( self, next );
	} );
	in( "SetMaterialVar", Kind::STRING, "its textures at this frame ($frame)", []( limen::Entity& e, const limen::io::Message& msg ) {
		const auto values = ::numbers( msg.parameter.string() );
		if ( !values.empty() ) show( e.as<limen::Object>(), values[0] );
	} );
	in( "StartFloatLerp", Kind::STRING, "\"<from> <to> <seconds> <loop>\": run from one frame to another", []( limen::Entity& e, const limen::io::Message& msg ) {
		const auto v = ::numbers( msg.parameter.string() );
		if ( v.size() >= 3 ) ::runFrom( e.as<limen::Object>(), v[0], v[1], v[2], v.size() > 3 && v[3] != 0.0f, false );
	} );
	in( "StartAnimSequence", Kind::STRING, "\"<first> <last> <frames a second> <loop>\": its frames in turn", []( limen::Entity& e, const limen::io::Message& msg ) {
		const auto v = ::numbers( msg.parameter.string() );
		if ( v.size() >= 3 && v[2] > 0.0f ) ::runFrom( e.as<limen::Object>(), v[0], v[1], ( std::fabs( v[1] - v[0] ) + 1.0f ) / v[2], v.size() > 3 && v[3] != 0.0f, true );
	} );
}
void limen::TextureFrameBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	if ( !m.run.running ) { this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	const double at = ::now();
	const float frame = frameAt( m, at );
	::apply( self, frame );
	m.run.frame = frame;
	// a run once ends at its last; otherwise each frame as it comes
	if ( !m.run.loop && at >= m.run.start + m.run.seconds ) { m.run.running = false; this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	const float span = std::fabs( m.run.to - m.run.from ) + ( m.run.stepped ? 1.0f : 0.0f );
	const double step = span > 0.0f && m.run.seconds > 0.0f ? m.run.seconds / span : 0.1;
	this->sleepUntil( limen::scene::SLEEP_MOVER, token, at + std::max( step, 1.0 / 120.0 ) );
}
static limen::init::Registration TextureFrameBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::TextureFrameBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::TextureFrameBehavior::render( limen::Object& self ) {}
void limen::TextureFrameBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TextureFrameBehavior::State::properties() {
	using Self = limen::TextureFrameBehavior::State;
	static const auto table = limen::property::table<Self>( "textureFrame", {
		LIMEN_PROPERTY( textures, "textureFrame.textures", "the textures it shows a frame of, by key" ),
		LIMEN_PROPERTY( wrap, "textureFrame.wrap", "one on from the last is the first" ),
	} );
	return table;
}
// the frame shown and a run under way
void limen::TextureFrameBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.f32( this->run.frame );
	writer.u8( this->run.running ? 1 : 0 );
	if ( !this->run.running ) return;
	writer.f32( this->run.from ); writer.f32( this->run.to ); writer.f32( this->run.seconds ); writer.f32( (float) ( ::now() - this->run.start ) );
	writer.u8( ( this->run.loop ? 1 : 0 ) | ( this->run.stepped ? 2 : 0 ) );
}
void limen::TextureFrameBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	this->run.frame = reader.f32();
	this->run.running = reader.u8() != 0;
	if ( this->run.running ) {
		this->run.from = reader.f32(); this->run.to = reader.f32(); this->run.seconds = reader.f32(); this->run.start = ::now() - reader.f32();
		const uint8_t flags = reader.u8();
		this->run.loop = ( flags & 1 ) != 0; this->run.stepped = ( flags & 2 ) != 0;
	}
	if ( this->run.frame >= 0.0f && !this->run.running ) ::apply( self, this->run.frame );
	self.wake();
}
