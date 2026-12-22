#include <limen/engine/object/freeze.h>

#include <limen/utils/math/physics.h>
#include <limen/engine/object/behavior.h>

void limen::object::freeze( limen::Object& entity, bool frozen ) {
	if ( entity.frozen() == frozen ) return;
	entity.freeze( frozen );
	if ( entity.hasComponent<pod::PhysicsBody>() ) limen::physics::freeze( entity.getComponent<pod::PhysicsBody>(), frozen );
}

bool limen::object::persists( limen::Object& entity ) {
	return entity.hasComponent<limen::ObjectBehavior::State>() && entity.getComponent<limen::ObjectBehavior::State>().region.persist;
}
