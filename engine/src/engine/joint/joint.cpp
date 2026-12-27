#include "joint.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/sound/sound.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::JointBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::JointBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::JointBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float RADIANS = 3.14159265f / 180.0f;
	constexpr uint32_t PATIENCE = 20; // looks for its bodies a quarter second apart this many times, then says so and waits to be told

	pod::Transform<> worldOf( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ); }
	// the space its place is in: its parent's
	pod::Transform<> spaceOf( limen::Object& e ) { const auto& t = e.getComponent<pod::Transform<>>(); return t.reference ? limen::transform::flatten( *t.reference ) : pod::Transform<>{}; }
	// its own body, still and meeting nothing, for an end held to the world (the world of what it holds)
	pod::PhysicsBody& anchorOf( limen::Object& self, limen::physics::World& world ) {
		auto& body = self.getComponent<pod::PhysicsBody>();
		if ( !body.world ) {
			limen::physics::create( world, self, 0.0f );
			body.collider.category = body.collider.mask = 0;
		}
		return body;
	}
	// what it made, in the world it made it in
	pod::Constraint* madeOf( limen::Object& self ) {
		auto* world = self.getComponent<State>().run.world;
		return world ? limen::physics::constraintOf( *world, self ) : nullptr;
	}
	// what it names, with a body in the world; NULL: not yet (`named`: something is called that)
	limen::Object* bodied( limen::Object& self, const limen::stl::string& name, bool& named ) {
		auto* io = limen::io::stateOf( self );
		if ( !io ) return nullptr;
		for ( auto* e : limen::io::targets( *io, name, &self ) ) {
			named = true;
			auto& o = e->as<limen::Object>();
			if ( o.hasComponent<pod::PhysicsBody>() && o.getComponent<pod::PhysicsBody>().world ) return &o;
		}
		return nullptr;
	}
	void takeOut( limen::Object& self ) { while ( auto* c = ::madeOf( self ) ) limen::physics::unconstrain( *c ); }
	// its motor as it is told: a hinge's or slider's grip at rest, else its speed with its strength
	void drive( limen::Object& self, pod::Constraint& c ) {
		const auto& m = self.getComponent<State>();
		if ( m.kind != limen::JointBehavior::HINGE && m.kind != limen::JointBehavior::SLIDER && m.kind != limen::JointBehavior::MOTOR ) return;
		// (a's turn or slide on b; the solver's is b's on a, but a motor's: it turns its a as the solver's b)
		const bool angular = m.kind != limen::JointBehavior::SLIDER;
		const float speed = ( angular ? m.speed * RADIANS : m.speed * m.units ) * ( m.kind == limen::JointBehavior::MOTOR ? 1.0f : -1.0f );
		if ( speed == 0.0f && m.friction <= 0.0f && m.kind != limen::JointBehavior::MOTOR ) { c.motor.enabled = false; return; }
		float strength = speed == 0.0f && m.friction > 0.0f ? m.friction : m.torque;
		if ( strength <= 0.0f ) {
			// what reaches its speed in its spin-up: the turned body's inertia about its axis times that acceleration, else at once
			strength = 1.0e6f;
			if ( m.spinup > 0.0f && angular && c.b->inverseMass > 0.0f ) {
				const auto axis = limen::quaternion::rotate( limen::quaternion::inverse( c.b->transform ? c.b->transform->orientation : pod::Quaternion<>{ 0, 0, 0, 1 } ), m.run.axis );
				const float inverse = axis.x * axis.x * c.b->inverseInertiaTensor.x + axis.y * axis.y * c.b->inverseInertiaTensor.y + axis.z * axis.z * c.b->inverseInertiaTensor.z;
				if ( inverse > 0.0f ) strength = std::fabs( speed ) / m.spinup / inverse;
			}
		}
		limen::physics::constrainMotor( c, speed, strength );
	}
	// made where it holds them; false while a body it names is not in the world yet
	bool make( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		bool namedA = false, namedB = false;
		limen::Object* a = m.a.empty() ? nullptr : ::bodied( self, m.a, namedA );
		limen::Object* b = m.b.empty() ? nullptr : ::bodied( self, m.b, namedB );
		if ( ( !m.a.empty() && !a ) || ( !m.b.empty() && !b ) ) {
			// (one naming nothing holds nothing, as Source's: d1_trainstation_02's swings; one naming what has no body says so)
			const bool named = ( m.a.empty() || a || namedA ) && ( m.b.empty() || b || namedB );
			if ( ++m.run.tries == PATIENCE ) {
				if ( named ) { LIMEN_MSG_WARNING( "joint {}: {} has no body", self.name(), !m.a.empty() && !a ? m.a : m.b ); }
				else { LIMEN_MSG_INFO( "joint {}: nothing is called {}: it holds nothing", self.name(), !m.a.empty() && !namedA ? m.a : m.b ); }
			}
			return false;
		}
		if ( !a && !b ) { LIMEN_MSG_WARNING( "joint {}: holds nothing", self.name() ); m.on = false; return true; }
		// a motor turns `a` about the world; an end held to the world is its own still body there
		auto& world = *( a ? a : b )->getComponent<pod::PhysicsBody>().world;
		if ( m.kind == limen::JointBehavior::MOTOR && !a ) { LIMEN_MSG_WARNING( "joint {}: a motor turns nothing", self.name() ); m.on = false; return true; }
		auto& bodyA = a && m.kind != limen::JointBehavior::MOTOR ? a->getComponent<pod::PhysicsBody>() : ::anchorOf( self, world );
		auto& bodyB = m.kind == limen::JointBehavior::MOTOR ? a->getComponent<pod::PhysicsBody>() : b ? b->getComponent<pod::PhysicsBody>() : ::anchorOf( self, world );
		if ( &bodyA == &bodyB ) { LIMEN_MSG_WARNING( "joint {}: holds {} to itself", self.name(), m.a ); m.on = false; return true; }
		// its places in a's space as first made, then from there
		const auto frameOf = [&]() { return a && m.kind != limen::JointBehavior::MOTOR ? ::worldOf( *a ) : pod::Transform<>{}; };
		const auto frame = frameOf();
		if ( !m.run.framed ) {
			const auto space = ::spaceOf( self );
			const auto at = ::worldOf( self ).position;
			m.run.point = limen::transform::applyInverse( frame, at );
			m.run.axis = limen::quaternion::rotate( limen::quaternion::inverse( frame.orientation ), limen::vector::normalize( limen::quaternion::rotate( space.orientation, m.axis ) ) );
			m.run.to = limen::transform::applyInverse( frame, limen::vector::isValid( m.to ) ? limen::transform::apply( space, m.to ) : at );
			m.run.framed = true;
		}
		const auto point = limen::transform::apply( frame, m.run.point ), to = limen::transform::apply( frame, m.run.to );
		const auto axis = limen::quaternion::rotate( frame.orientation, m.run.axis );

		auto& c = limen::physics::constrain( bodyA, bodyB );
		m.run.world = &world;
		c.owner = &self;
		c.collide = m.collide;
		c.breakForce = m.breakForce;
		c.breakTorque = m.breakTorque;
		switch ( m.kind ) {
			case limen::JointBehavior::BALL: limen::physics::constrainBallSocket( c, point ); break;
			case limen::JointBehavior::HINGE: limen::physics::constrainHinge( c, point, axis ); break;
			case limen::JointBehavior::SLIDER: {
				// its ends from where b is now, which they take in
				const float now = b ? limen::vector::dot( axis, ::worldOf( *b ).position - point ) : 0.0f;
				const float lower = std::isnan( m.min ) ? -FLT_MAX : std::min( 0.0f, m.min - now ), upper = std::isnan( m.max ) ? FLT_MAX : std::max( 0.0f, m.max - now );
				limen::physics::constrainSlider( c, point, axis, lower, upper );
			} break;
			case limen::JointBehavior::WELD: limen::physics::constrainWeld( c, point, axis ); break;
			case limen::JointBehavior::LENGTH:
				limen::physics::constrainDistance( c, point, to, !m.rigid );
				if ( !std::isnan( m.length ) ) c.distance.targetDistance = std::max( 0.0f, m.length );
			break;
			case limen::JointBehavior::SPRING:
				limen::physics::constrainSpring( c, point, to, m.stiffness, m.damping );
				if ( !std::isnan( m.length ) ) c.spring.restLength = std::max( 0.0f, m.length );
			break;
			case limen::JointBehavior::RAGDOLL: limen::physics::constrainRagdoll( c, point, m.lower, m.upper ); break;
			case limen::JointBehavior::MOTOR: limen::physics::constrainSpin( c, axis, 0.0f, 0.0f ); break;
			case limen::JointBehavior::APART: c.type = pod::ConstraintType::APART; c.collide = false; break; // (only kept from meeting)
		}
		::drive( self, c );
		m.run.tries = 0;
		return true;
	}
	void broke( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		::takeOut( self );
		if ( m.broken ) return;
		limen::property::set( self, "joint.broken", true );
		if ( !m.breakSound.empty() ) limen::sound::playAt( ::worldOf( self ).position, m.breakSound );
		limen::io::fire( self, "OnBreak" );
	}
	void changed( limen::Entity& e, const limen::property::Property& ) {
		// made again as it now says, where it held them
		auto& self = e.as<limen::Object>();
		::takeOut( self );
		self.wake();
	}
	static limen::init::Registration jointProperties( []{ limen::property::bind<limen::JointBehavior::State>( ::changed ); } );
}

bool limen::JointBehavior::made( limen::Object& self ) { auto* c = ::madeOf( self ); return c && !c->broken; }

void limen::JointBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "TurnOn", Kind::NONE, "holds them again, where they are now if it broke", []( limen::Entity& e, const limen::io::Message& ) {
		auto& m = e.getComponent<State>();
		if ( m.broken ) m.run.framed = false;
		limen::property::set( e, "joint.broken", false );
		limen::property::set( e, "joint.on", true );
	} );
	in( "TurnOff", Kind::NONE, "lets them go until turned on", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "joint.on", false ); } );
	in( "Break", Kind::NONE, "breaks now", []( limen::Entity& e, const limen::io::Message& ) { if ( e.getComponent<State>().on ) ::broke( e.as<limen::Object>() ); } );
	// (an apart one's, Source's logic_collision_pair's: the two meet again, or not)
	in( "EnableCollisions", Kind::NONE, "an apart one: they meet (it lets them go)", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "joint.on", false ); } );
	in( "DisableCollisions", Kind::NONE, "an apart one: they do not meet (it holds them)", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "joint.on", true ); } );
	// its motor's speed (Source's names for it on each of its joints)
	for ( const char* name : { "SetSpeed", "SetAngularVelocity", "SetVelocity" } ) in( name, Kind::FLOAT, "its motor's speed, degrees/s (a slider's units/s)", []( limen::Entity& e, const limen::io::Message& msg ) {
		e.getComponent<State>().speed = msg.parameter.number;
		if ( auto* c = ::madeOf( e.as<limen::Object>() ) ) { ::drive( e.as<limen::Object>(), *c ); impl::wakeBody( *c->a ); impl::wakeBody( *c->b ); }
	} );
	in( "SetHingeFriction", Kind::FLOAT, "its grip on its turn at rest, N m", []( limen::Entity& e, const limen::io::Message& msg ) { limen::property::set( e, "joint.friction", msg.parameter.number ); } );
	in( "SetSpringLength", Kind::FLOAT, "a spring's length at rest, metres", []( limen::Entity& e, const limen::io::Message& msg ) { limen::property::set( e, "joint.length", msg.parameter.number ); } );
	in( "SetSpringConstant", Kind::FLOAT, "a spring's stiffness", []( limen::Entity& e, const limen::io::Message& msg ) { limen::property::set( e, "joint.stiffness", msg.parameter.number ); } );
	in( "SetSpringDamping", Kind::FLOAT, "a spring's damping", []( limen::Entity& e, const limen::io::Message& msg ) { limen::property::set( e, "joint.damping", msg.parameter.number ); } );
	limen::io::declare( self, limen::io::Output{ "OnBreak", Kind::NONE, "it broke" } );
	self.wake();
}
void limen::JointBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	if ( !m.on || m.broken ) { ::takeOut( self ); this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	if ( auto* c = ::madeOf( self ) ) {
		if ( c->broken ) ::broke( self );
		this->sleepAt( limen::scene::SLEEP_MOVER, token );
		return;
	}
	if ( ::make( self ) || m.run.tries >= PATIENCE ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
	else this->sleepUntil( limen::scene::SLEEP_MOVER, token, limen::time::simulation::current + 0.25 );
}
static limen::init::Registration JointBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::JointBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::JointBehavior::render( limen::Object& self ) {}
void limen::JointBehavior::destroy( limen::Object& self ) { ::takeOut( self ); }
#undef this

const limen::property::Table& limen::JointBehavior::State::properties() {
	using Self = limen::JointBehavior::State;
	static const auto table = limen::property::table<Self>( "joint", {
		LIMEN_PROPERTY( kind, "joint.kind", "how it holds them" ).named( { { "ball", BALL }, { "hinge", HINGE }, { "slider", SLIDER }, { "weld", WELD }, { "fixed", WELD },
			{ "length", LENGTH }, { "rope", LENGTH }, { "spring", SPRING }, { "ragdoll", RAGDOLL }, { "motor", MOTOR }, { "apart", APART } } ),
		LIMEN_PROPERTY( a, "joint.a", "what it holds, by name; none: the world" ),
		LIMEN_PROPERTY( b, "joint.b", "what it holds it to, by name; none: the world" ),
		LIMEN_PROPERTY( axis, "joint.axis", "a hinge's, slider's or motor's axis, in its parent's space" ),
		LIMEN_PROPERTY( to, "joint.to", "a length's or spring's end on b, in its parent's space; unset: the joint's place" ),
		LIMEN_PROPERTY( length, "joint.length", "a length's or spring's length; unset: as far as its ends are" ),
		LIMEN_PROPERTY( rigid, "joint.rigid", "a length is a rod, else it only pulls" ),
		LIMEN_PROPERTY( min, "joint.min", "a slider's near end along its axis from the joint's place, metres; unset: none" ),
		LIMEN_PROPERTY( max, "joint.max", "a slider's far end, metres; unset: none" ),
		LIMEN_PROPERTY( lower, "joint.lower", "a ragdoll joint's least turn about each axis, radians" ),
		LIMEN_PROPERTY( upper, "joint.upper", "a ragdoll joint's most turn about each axis, radians" ),
		LIMEN_PROPERTY( stiffness, "joint.stiffness", "a spring's stiffness" ).min( 0 ),
		LIMEN_PROPERTY( damping, "joint.damping", "a spring's damping" ).min( 0 ),
		LIMEN_PROPERTY( friction, "joint.friction", "a hinge's or slider's grip at rest, N m or N" ).min( 0 ),
		LIMEN_PROPERTY( speed, "joint.speed", "its motor's speed, degrees/s (a slider's units/s)" ),
		LIMEN_PROPERTY( units, "joint.units", "a slider's metres per unit of speed" ).min( 0 ),
		LIMEN_PROPERTY( torque, "joint.torque", "its motor's strength, N m or N; unset: by its spin-up" ).min( 0 ),
		LIMEN_PROPERTY( spinup, "joint.spinup", "a motor's seconds to its speed from rest, by what it turns' inertia" ).min( 0 ),
		LIMEN_PROPERTY( breakForce, "joint.break.force", "the force that breaks it, N; 0: never" ).min( 0 ),
		LIMEN_PROPERTY( breakTorque, "joint.break.torque", "the torque that breaks it, N m; 0: never" ).min( 0 ),
		LIMEN_PROPERTY( breakSound, "joint.break.sound", "heard as it breaks" ),
		LIMEN_PROPERTY( collide, "joint.collide", "what it holds still meet" ),
		LIMEN_PROPERTY( on, "joint.on", "it holds them" ),
		LIMEN_PROPERTY( broken, "joint.broken", "it broke (TurnOn mends it)" ),
	} );
	return table;
}
// where it held them, in a's space
void limen::JointBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( this->run.framed ? 1 : 0 );
	if ( !this->run.framed ) return;
	writer.vec3( this->run.point ); writer.vec3( this->run.axis ); writer.vec3( this->run.to );
}
void limen::JointBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	this->run.framed = reader.u8() != 0;
	if ( this->run.framed ) { this->run.point = reader.vec3(); this->run.axis = reader.vec3(); this->run.to = reader.vec3(); }
	::takeOut( self );
	self.wake();
}
