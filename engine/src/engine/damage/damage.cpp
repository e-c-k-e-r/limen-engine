#include <limen/engine/damage/damage.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/physics.h>

#include "../volume/behavior.h"

#include <algorithm>

bool limen::damage::apply( limen::Entity& target, float amount, uint32_t kind, size_t inflictor, size_t attacker ) {
	if ( amount == 0.0f || !target.hasComponent<limen::HealthBehavior::State>() ) return false;
	return limen::HealthBehavior::hurt( target.as<limen::Object>(), amount, kind, inflictor, attacker );
}
size_t limen::damage::contacts( limen::Object& self, float amount, uint32_t kind ) {
	if ( amount == 0.0f || !self.hasComponent<pod::PhysicsBody>() ) return 0;
	auto& body = self.getComponent<pod::PhysicsBody>();
	if ( !body.world || !limen::physics::hasCollisionEvents( body ) ) return 0;
	limen::stl::vector<limen::Entity*> hit;
	for ( const auto& event : limen::physics::getCollisionEvents( body ) ) {
		if ( event.state == pod::CollisionState::EXIT ) continue;
		const auto* other = event.a && event.a->object == &self ? event.b : event.a;
		if ( !other || !other->object || other->object == &self || other->inverseMass == 0.0f ) continue; // (what does not move is not in its way)
		if ( std::find( hit.begin(), hit.end(), other->object ) == hit.end() ) hit.emplace_back( other->object );
	}
	size_t took = 0;
	for ( auto* entity : hit ) took += apply( *entity, amount, kind, self.uid(), self.uid() ) ? 1 : 0;
	return took;
}
