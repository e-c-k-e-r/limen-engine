#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::PushBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PushBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::PushBehavior::Metadata;

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization pushProperties( []{ uf::property::bind<ext::PushBehavior::Metadata>( ::changed ); } );
}

pod::Vector3f ext::PushBehavior::pushed( const pod::Vector3f& velocity, const pod::Vector3f& way, float speed ) {
	const float along = uf::vector::dot( velocity, way );
	return along < speed ? velocity + way * ( speed - along ) : velocity;
}
// what is in its trigger and moves goes its way at its speed at least, each tick it is in it
void ext::PushBehavior::during( uf::Object& self ) {
	const auto& m = this->getComponent<Metadata>();
	const float n = uf::vector::norm( m.direction );
	if ( n < 1.0e-6f || m.speed <= 0.0f ) return;
	const auto& transform = this->getComponent<pod::Transform<>>();
	const auto way = uf::quaternion::rotate( uf::transform::flatten( transform ).orientation, m.direction / n ); // (its own way, in the world)
	for ( size_t uid : ext::TriggerBehavior::touching( self ) ) {
		auto* other = uf::Entity::find( uid );
		if ( !other || !other->hasComponent<pod::PhysicsBody>() ) continue;
		auto& body = other->getComponent<pod::PhysicsBody>();
		if ( !body.world || body.inverseMass == 0.0f || body.activity.kinematic ) continue;
		const auto velocity = pushed( body.velocity, way, m.speed );
		if ( !( velocity == body.velocity ) ) uf::physics::setVelocity( body, velocity );
	}
}

void ext::PushBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
}
void ext::PushBehavior::tick( uf::Object& self ) {}
void ext::PushBehavior::render( uf::Object& self ) {}
void ext::PushBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::PushBehavior::Metadata::properties() {
	using Self = ext::PushBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "push", {
		UF_PROPERTY( direction, "push.direction", "push direction, own space" ),
		UF_PROPERTY( speed, "push.speed", "min speed along it, m/s" ).min( 0 ),
	} );
	return table;
}
// what a record keeps: nothing
void ext::PushBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::PushBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
