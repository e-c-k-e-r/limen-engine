#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/effect/rope.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <cmath>

void limen::rope::start( Simulation& s, const pod::Vector3f& from, const pod::Vector3f& to, size_t nodes, float slack ) {
	nodes = std::clamp<size_t>( nodes, 2, 64 );
	s.x.resize( nodes );
	for ( size_t i = 0; i < nodes; ++i ) s.x[i] = from + ( to - from ) * ( (float) i / (float) ( nodes - 1 ) );
	s.previous = s.x;
	s.rest = std::max( 0.0f, ( limen::vector::norm( to - from ) + slack ) / (float) ( nodes - 1 ) );
	s.accumulator = 0.0f;
}
bool limen::rope::step( Simulation& s, const pod::Vector3f& from, const pod::Vector3f& to, const pod::Vector3f& gravity, float dt, float still ) {
	const size_t n = s.x.size();
	if ( n < 2 ) return false;
	s.accumulator += std::min( dt, 0.25f );
	bool moved = false;
	const auto hold = [&]() { if ( s.startHeld ) s.x.front() = from; if ( s.endHeld ) s.x.back() = to; };
	while ( s.accumulator >= STEP ) {
		s.accumulator -= STEP;
		const pod::Vector3f a = gravity + s.push;
		s.push *= 0.95f;
		for ( size_t i = 0; i < n; ++i ) {
			const pod::Vector3f was = s.x[i];
			s.x[i] = s.x[i] + ( s.x[i] - s.previous[i] ) * 0.98f + a * ( 0.5f * STEP * STEP );
			s.previous[i] = was;
		}
		// springs only pull, three times over, each end put back after
		for ( int iteration = 0; iteration < 3; ++iteration ) {
			for ( size_t i = 0; i + 1 < n; ++i ) {
				pod::Vector3f d = s.x[i + 1] - s.x[i];
				const float length = limen::vector::norm( d );
				if ( length <= s.rest || length < 1.0e-9f ) continue;
				d = d * ( 1.0f - s.rest / length );
				const bool firstHeld = i == 0 && s.startHeld, lastHeld = i + 1 == n - 1 && s.endHeld;
				if ( firstHeld && lastHeld ) continue;
				if ( firstHeld ) s.x[i + 1] -= d;
				else if ( lastHeld ) s.x[i] += d;
				else { s.x[i] += d * 0.5f; s.x[i + 1] -= d * 0.5f; }
			}
			hold();
		}
		for ( size_t i = 0; i < n; ++i ) if ( limen::vector::magnitude( s.x[i] - s.previous[i] ) > still * still ) moved = true;
	}
	return moved;
}
limen::stl::vector<pod::Vector3f> limen::rope::curve( const Simulation& s, uint32_t between ) {
	limen::stl::vector<pod::Vector3f> out;
	const size_t n = s.x.size();
	if ( n == 0 ) return out;
	out.reserve( n + ( n - 1 ) * between );
	const auto at = [&]( int64_t i ) { return s.x[(size_t) std::clamp<int64_t>( i, 0, (int64_t) n - 1 )]; };
	for ( size_t i = 0; i + 1 < n; ++i ) {
		out.emplace_back( s.x[i] );
		const pod::Vector3f p0 = at( (int64_t) i - 1 ), p1 = at( i ), p2 = at( i + 1 ), p3 = at( (int64_t) i + 2 );
		for ( uint32_t k = 1; k <= between; ++k ) {
			const float t = (float) k / (float) ( between + 1 ), t2 = t * t, t3 = t2 * t;
			out.emplace_back( ( p1 * 2.0f + ( p2 - p0 ) * t + ( p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3 ) * t2 + ( p1 * 3.0f - p0 - p2 * 3.0f + p3 ) * t3 ) * 0.5f );
		}
	}
	out.emplace_back( s.x.back() );
	return out;
}

// a rope from its place to another's (or hanging), sagging by its slack, swinging as its ends move, drawn as a strip of its picture lit by where
// its nodes are (Source's keyframe_rope and move_rope). Ticks while it moves or an end does, a few times a second else
namespace limen {
	namespace RopeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string to = ""; // its other end, by name; none: it hangs from its place
			float slack = 0.0f, length = 1.0f; // metres more than its ends are apart; a hanging one's length
			uint32_t nodes = 5, between = 2; // its nodes, and points drawn between each two
			float width = 0.05f;
			limen::stl::string image = "";
			float texel = 0.0f; // metres along a texel of its picture is; 0: once a node to node
			pod::Vector3f gravity = { 0, -9.81f, 0 };
			bool loose = false; // its far end hangs free
			// runtime: its shape, where its ends were, its nodes' light
			struct { limen::rope::Simulation simulation; bool started = false; pod::Vector3f from = {}, to = {}; limen::stl::vector<pod::Vector4f> light; uint32_t tries = 0; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::RopeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RopeBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::RopeBehavior::State;
	using Kind = limen::io::Kind;
	constexpr double REST = 0.25; // seconds between looks at its ends while still
	static limen::init::Registration ropeProperties( []{ limen::property::bind<limen::RopeBehavior::State>( []( limen::Entity& e, const limen::property::Property& ) { e.getComponent<State>().run.started = false; e.wake(); } ); } );
	pod::Vector3f worldOf( limen::Entity& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ).position; }
	// its ends now: its own place, and its other's or below it; false while its other is not there
	bool ends( limen::Object& self, State& m, pod::Vector3f& from, pod::Vector3f& to ) {
		from = ::worldOf( self );
		if ( m.to.empty() ) { to = from + pod::Vector3f{ 0, -m.length, 0 }; return true; }
		auto* io = limen::io::stateOf( self );
		const auto found = io ? limen::io::targets( *io, m.to, &self ) : limen::stl::vector<limen::Entity*>{};
		if ( found.empty() || !found.front()->hasComponent<pod::Transform<>>() ) return false;
		to = ::worldOf( *found.front() );
		return true;
	}
	// its nodes' light: what the scene's ambient probes have about there, else a dim grey (a rope is in a lit room's shade more than not)
	void light( limen::Object& self, State& m ) {
		m.run.light.assign( m.run.simulation.x.size(), pod::Vector4f{ 0.25f, 0.25f, 0.25f, 1 } );
		auto& scene = self.getRootParent<limen::Object>();
		if ( !scene.hasComponent<pod::AmbientProbes>() ) return;
		const auto& probes = scene.getComponent<pod::AmbientProbes>();
		if ( limen::graph::ambient::empty( probes ) ) return;
		for ( size_t i = 0; i < m.run.light.size(); ++i ) {
			pod::Vector3f cube[6];
			if ( !limen::graph::ambient::sample( probes, m.run.simulation.x[i], cube, 16.0f ) ) continue;
			pod::Vector3f sum = {};
			for ( const auto& face : cube ) sum += face;
			sum = sum / 6.0f;
			m.run.light[i] = { std::min( 1.0f, sum.x ), std::min( 1.0f, sum.y ), std::min( 1.0f, sum.z ), 1.0f };
		}
	}
	void draw( limen::Object& self, State& m ) {
		limen::effect::Strip strip;
		strip.points = limen::rope::curve( m.run.simulation, m.between );
		strip.image = m.image;
		strip.width = m.width;
		strip.texel = m.texel;
		// each drawn point's light, between its nodes'
		const size_t n = m.run.simulation.x.size(), per = m.between + 1;
		strip.colors.reserve( strip.points.size() );
		for ( size_t k = 0; k < strip.points.size(); ++k ) {
			const size_t i = std::min( k / per, n - 1 ), j = std::min( i + 1, n - 1 );
			const float t = (float) ( k % per ) / (float) per;
			const auto a = i < m.run.light.size() ? m.run.light[i] : pod::Vector4f{ 1, 1, 1, 1 }, b = j < m.run.light.size() ? m.run.light[j] : a;
			strip.colors.emplace_back( a + ( b - a ) * t );
		}
		limen::effect::holdStrip( self.uid(), std::move( strip ) );
	}
}

void limen::RopeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Break", Kind::NONE, "it lets go of its place and hangs from its other end", []( limen::Entity& e, const limen::io::Message& ) {
		auto& m = e.getComponent<State>();
		m.run.simulation.startHeld = false;
		e.wake();
	} } );
	limen::io::declare( self, limen::io::Input{ "SetForce", Kind::VECTOR, "pushed so (an acceleration, fading)", []( limen::Entity& e, const limen::io::Message& msg ) {
		e.getComponent<State>().run.simulation.push += msg.parameter.vector;
		e.wake();
	} } );
	self.wake();
}
void limen::RopeBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	const double at = limen::time::simulation::current;
	pod::Vector3f from, to;
	if ( !::ends( self, m, from, to ) ) {
		if ( ++m.run.tries < 40 ) this->sleepUntil( limen::scene::SLEEP_MOVER, token, at + REST );
		else this->sleepAt( limen::scene::SLEEP_MOVER, token );
		return;
	}
	// made where its ends are, hung there a while as Source's are before it is first seen
	if ( !m.run.started ) {
		limen::rope::start( m.run.simulation, from, to, m.nodes, m.to.empty() ? m.length - limen::vector::norm( to - from ) : m.slack );
		m.run.simulation.endHeld = !m.loose && !m.to.empty();
		for ( int i = 0; i < 250; ++i ) limen::rope::step( m.run.simulation, from, to, m.gravity, limen::rope::STEP );
		m.run.from = from; m.run.to = to;
		m.run.started = true;
		::light( self, m );
		::draw( self, m );
	}
	// still, with its ends where they were: looked at now and then
	const bool endsMoved = limen::vector::magnitude( from - m.run.from ) > 1.0e-6f || limen::vector::magnitude( to - m.run.to ) > 1.0e-6f;
	m.run.from = from; m.run.to = to;
	const bool moved = limen::rope::step( m.run.simulation, from, to, m.gravity, limen::time::simulation::delta ) || endsMoved || limen::vector::magnitude( m.run.simulation.push ) > 1.0e-4f;
	if ( moved ) {
		::draw( self, m );
		this->stayAwake( limen::scene::SLEEP_MOVER );
		return;
	}
	this->sleepUntil( limen::scene::SLEEP_MOVER, token, at + REST );
}
static limen::init::Registration RopeBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::RopeBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::RopeBehavior::render( limen::Object& self ) {}
void limen::RopeBehavior::destroy( limen::Object& self ) { limen::effect::release( self.uid() ); }
#undef this

const limen::property::Table& limen::RopeBehavior::State::properties() {
	using Self = limen::RopeBehavior::State;
	static const auto table = limen::property::table<Self>( "rope", {
		LIMEN_PROPERTY( to, "rope.to", "its other end, by name; none: it hangs from its place" ),
		LIMEN_PROPERTY( slack, "rope.slack", "metres longer than its ends are apart (less: taut)" ),
		LIMEN_PROPERTY( length, "rope.length", "a hanging one's length, metres" ).min( 0 ),
		LIMEN_PROPERTY( nodes, "rope.nodes", "how many points it bends at" ).min( 2 ),
		LIMEN_PROPERTY( between, "rope.between", "points drawn between each two along a curve" ),
		LIMEN_PROPERTY( width, "rope.width", "metres across" ).min( 0 ),
		LIMEN_PROPERTY( image, "rope.image", "its picture" ),
		LIMEN_PROPERTY( texel, "rope.texel", "metres along a texel of its picture is; 0: once between two nodes" ).min( 0 ),
		LIMEN_PROPERTY( gravity, "rope.gravity", "what pulls it, m/s^2" ),
		LIMEN_PROPERTY( loose, "rope.loose", "its far end hangs free" ),
	} );
	return table;
}
void limen::RopeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::RopeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
