#include <uf/engine/object/freeze.h>

#include <uf/utils/math/physics.h>
#include <uf/engine/object/behavior.h>

void uf::object::freeze( uf::Object& entity, bool frozen ) {
	if ( entity.frozen() == frozen ) return;
	entity.freeze( frozen );
	if ( entity.hasComponent<pod::PhysicsBody>() ) uf::physics::freeze( entity.getComponent<pod::PhysicsBody>(), frozen );
}

bool uf::object::persists( uf::Object& entity ) {
	return entity.hasComponent<uf::ObjectBehavior::State>() && entity.getComponent<uf::ObjectBehavior::State>().region.persist;
}
