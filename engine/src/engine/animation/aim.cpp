#include "aim.h"
#include <limen/engine/animation/animator.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AimBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AimBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AimBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float DEGREES = 180.0f / 3.14159265f;
	constexpr double RATE = 1.0 / 30.0; // its looks a second while on
	static limen::init::Registration aimProperties( []{ limen::property::bind<limen::AimBehavior::State>(); } );
	double now() { return limen::time::simulation::current; }
	pod::Transform<> worldOf( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ); }
	int32_t nodeNamed( const limen::graph::Model& model, const limen::stl::string& name ) {
		if ( name.empty() ) return -1;
		for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( limen::graph::nameOf( model, i ) == name ) return i;
		return -1;
	}
	// a model-space direction in the space of a node's parent
	pod::Vector3f underParent( limen::Animator* animator, const limen::graph::Model& model, int32_t node, const pod::Vector3f& direction ) {
		const int32_t parent = 0 <= node && node < (int32_t) model.nodes.size() ? model.nodes[node].parent : -1;
		if ( parent < 0 ) return direction;
		const auto inverse = limen::matrix::inverse( limen::animator::world( animator, parent ) );
		return limen::vector::normalize( limen::matrix::multiply<float>( inverse, direction, 0.0f ) );
	}
	// its bones and their rest, once its model is in; false while it is not
	bool ready( limen::Object& self, State& m, limen::Animator* animator ) {
		if ( m.run.ready ) return true;
		const auto& model = limen::graph::modelOf( self );
		m.run.yaw = ::nodeNamed( model, m.yaw );
		m.run.pitch = ::nodeNamed( model, m.pitch );
		if ( m.run.yaw < 0 && m.run.pitch < 0 ) return false;
		limen::animator::next( *animator );
		if ( m.run.yaw >= 0 ) { m.run.yawRest = limen::animator::pose( animator, m.run.yaw ).orientation; m.run.yawAxis = ::underParent( animator, model, m.run.yaw, { 0, 1, 0 } ); }
		if ( m.run.pitch >= 0 ) { m.run.pitchRest = limen::animator::pose( animator, m.run.pitch ).orientation; m.run.pitchAxis = ::underParent( animator, model, m.run.pitch, { 1, 0, 0 } ); }
		m.run.ready = true;
		return true;
	}
	// where the player's eye is, when it sees it in range past what does not move
	bool target( limen::Object& self, const State& m, pod::Vector3f& eye ) {
		if ( limen::scene::scenes.empty() ) return false;
		auto& scene = limen::scene::current();
		auto& player = scene.getController();
		if ( (limen::Entity*) &player == (limen::Entity*) &scene ) return false;
		eye = limen::transform::flatten( scene.getCamera( player ).transform ).position;
		const auto from = ::worldOf( self ).position;
		const float distance = limen::vector::norm( eye - from );
		if ( distance > m.range ) return false;
		if ( distance < 1.0e-3f ) return true;
		const pod::Ray ray = { from, ( eye - from ) / distance };
		const auto hit = limen::physics::rayCast( ray, limen::physics::getWorld(), distance, pod::Collider::CATEGORY_STATIC );
		return !( hit.hit && hit.contact.penetration < distance - 0.1f );
	}
}

pod::Vector2f limen::AimBehavior::anglesOf( const pod::Vector3f& d ) {
	return { std::atan2( d.x, d.z ) * DEGREES, -std::atan2( d.y, std::sqrt( d.x * d.x + d.z * d.z ) ) * DEGREES };
}

void limen::AimBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "Enable", "it looks", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "aim.on", true ); e.wake(); } );
	in( "Disable", "it stops looking", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "aim.on", false ); } );
	in( "Toggle", "it looks if not, else stops", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "aim.on", !e.getComponent<State>().on ); e.wake(); } );
	in( "Ragdoll", "it stops looking and falls (its body held still moves)", []( limen::Entity& e, const limen::io::Message& ) {
		limen::property::set( e, "aim.on", false );
		limen::property::set( e, "physics.still", false );
	} );
	self.wake();
}
void limen::AimBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	const double at = ::now();
	const float dt = m.run.last < 0.0 ? 0.0f : (float) std::min( 0.25, at - m.run.last );
	m.run.last = at;
	if ( !m.on ) { m.run.last = -1.0; this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	auto* animator = limen::animator::of( self );
	if ( !animator || !::ready( self, m, animator ) ) { this->sleepUntil( limen::scene::SLEEP_MOVER, token, at + 0.5 ); return; }
	// toward the player while it sees it, else where it was
	pod::Vector3f eye;
	pod::Vector2f goal = m.run.turned;
	if ( ::target( self, m, eye ) ) {
		const auto local = limen::transform::applyInverse( ::worldOf( self ), eye ); // (its model's space)
		goal = anglesOf( local );
		goal.x = std::clamp( goal.x, m.yawLimits.x, m.yawLimits.y );
		goal.y = std::clamp( goal.y, m.pitchLimits.x, m.pitchLimits.y );
	}
	const float step = m.speed * dt;
	const auto toward = []( float from, float to, float step ) { return from < to ? std::min( to, from + step ) : std::max( to, from - step ); };
	m.run.turned = { toward( m.run.turned.x, goal.x, step ), toward( m.run.turned.y, goal.y, step ) };
	if ( m.run.yaw >= 0 ) limen::animator::pose( animator, m.run.yaw ).orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( m.run.yawAxis, m.run.turned.x / DEGREES ), m.run.yawRest );
	if ( m.run.pitch >= 0 ) limen::animator::pose( animator, m.run.pitch ).orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( m.run.pitchAxis, m.run.turned.y / DEGREES ), m.run.pitchRest );
	limen::animator::next( *animator );
	this->sleepUntil( limen::scene::SLEEP_MOVER, token, at + RATE );
}
static limen::init::Registration AimBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::AimBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::AimBehavior::render( limen::Object& self ) {}
void limen::AimBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::AimBehavior::State::properties() {
	using Self = limen::AimBehavior::State;
	static const auto table = limen::property::table<Self>( "aim", {
		LIMEN_PROPERTY( yaw, "aim.yaw", "the bone turned about its model's up, by name" ),
		LIMEN_PROPERTY( pitch, "aim.pitch", "the bone turned about its model's right, by name" ),
		LIMEN_PROPERTY( speed, "aim.speed", "degrees a second" ).min( 0 ),
		LIMEN_PROPERTY( range, "aim.range", "it sees the player this far, metres" ).min( 0 ),
		LIMEN_PROPERTY( yawLimits, "aim.yaw limits", "its least and most yaw, degrees" ),
		LIMEN_PROPERTY( pitchLimits, "aim.pitch limits", "its least and most pitch, degrees" ),
		LIMEN_PROPERTY( on, "aim.on", "it looks" ),
	} );
	return table;
}
void limen::AimBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::AimBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
