#include <uf/engine/damage/damage.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/physics.h>

#include "../ext/volume/behavior.h"

#include <algorithm>

bool uf::damage::apply( uf::Entity& target, float amount, uint32_t kind, size_t inflictor, size_t attacker ) {
	if ( amount == 0.0f || !target.hasComponent<ext::HealthBehavior::Metadata>() ) return false;
	return ext::HealthBehavior::hurt( target.as<uf::Object>(), amount, kind, inflictor, attacker );
}
size_t uf::damage::contacts( uf::Object& self, float amount, uint32_t kind ) {
	if ( amount == 0.0f || !self.hasComponent<pod::PhysicsBody>() ) return 0;
	auto& body = self.getComponent<pod::PhysicsBody>();
	if ( !body.world || !uf::physics::hasCollisionEvents( body ) ) return 0;
	uf::stl::vector<uf::Entity*> hit;
	for ( const auto& event : uf::physics::getCollisionEvents( body ) ) {
		if ( event.state == pod::CollisionState::EXIT ) continue;
		const auto* other = event.a && event.a->object == &self ? event.b : event.a;
		if ( !other || !other->object || other->object == &self || other->inverseMass == 0.0f ) continue; // (what does not move is not in its way)
		if ( std::find( hit.begin(), hit.end(), other->object ) == hit.end() ) hit.emplace_back( other->object );
	}
	size_t took = 0;
	for ( auto* entity : hit ) took += apply( *entity, amount, kind, self.uid(), self.uid() ) ? 1 : 0;
	return took;
}
