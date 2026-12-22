#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PushBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PushBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::PushBehavior::State;

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization pushProperties( []{ limen::property::bind<limen::PushBehavior::State>( ::changed ); } );
}

pod::Vector3f limen::PushBehavior::pushed( const pod::Vector3f& velocity, const pod::Vector3f& way, float speed ) {
	const float along = limen::vector::dot( velocity, way );
	return along < speed ? velocity + way * ( speed - along ) : velocity;
}
// each tick, those inside with a body move its way at its speed at least
void limen::PushBehavior::during( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	const float n = limen::vector::norm( m.direction );
	if ( n < 1.0e-6f || m.speed <= 0.0f ) return;
	const auto& transform = this->getComponent<pod::Transform<>>();
	const auto way = limen::quaternion::rotate( limen::transform::flatten( transform ).orientation, m.direction / n ); // its local direction in world space
	for ( size_t uid : limen::TriggerBehavior::touching( self ) ) {
		auto* other = limen::Entity::find( uid );
		if ( !other || !other->hasComponent<pod::PhysicsBody>() ) continue;
		auto& body = other->getComponent<pod::PhysicsBody>();
		if ( !body.world || body.inverseMass == 0.0f || body.activity.kinematic ) continue;
		const auto velocity = pushed( body.velocity, way, m.speed );
		if ( !( velocity == body.velocity ) ) limen::physics::setVelocity( body, velocity );
	}
}

void limen::PushBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
}
void limen::PushBehavior::tick( limen::Object& self ) {}
void limen::PushBehavior::render( limen::Object& self ) {}
void limen::PushBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::PushBehavior::State::properties() {
	using Self = limen::PushBehavior::State;
	static const auto table = limen::property::table<Self>( "push", {
		LIMEN_PROPERTY( direction, "push.direction", "push direction, own space" ),
		LIMEN_PROPERTY( speed, "push.speed", "min speed along it, m/s" ).min( 0 ),
	} );
	return table;
}
// nothing recorded
void limen::PushBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::PushBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
