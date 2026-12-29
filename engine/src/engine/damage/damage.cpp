#include <limen/engine/damage/damage.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/physics.h>

#include "../volume/behavior.h"
#include <limen/engine/npc/behavior.h>

#include <algorithm>
#include <cmath>

namespace {
	struct Named { const char* name; uint32_t kind; };
	constexpr Named KINDS[] = {
		{ "crush", limen::damage::CRUSH }, { "bullet", limen::damage::BULLET }, { "slash", limen::damage::SLASH }, { "burn", limen::damage::BURN },
		{ "fall", limen::damage::FALL }, { "blast", limen::damage::BLAST }, { "club", limen::damage::CLUB }, { "shock", limen::damage::SHOCK },
		{ "energy", limen::damage::ENERGY }, { "poison", limen::damage::POISON }, { "radiation", limen::damage::RADIATION }, { "acid", limen::damage::ACID },
		{ "dissolve", limen::damage::DISSOLVE }, { "pierce", limen::damage::PIERCE }, { "emp", limen::damage::EMP }, { "cold", limen::damage::COLD },
		{ "psi", limen::damage::PSI },
	};
}
uint32_t limen::damage::kindNamed( const limen::stl::string& name ) {
	for ( const auto& k : ::KINDS ) if ( name == k.name ) return k.kind;
	return GENERIC;
}
limen::stl::string limen::damage::nameOf( uint32_t kind ) {
	for ( const auto& k : ::KINDS ) if ( kind == k.kind ) return k.name;
	return "";
}
bool limen::damage::apply( limen::Entity& target, float amount, uint32_t kind, size_t inflictor, size_t attacker ) {
	// an NPC knows what hurt it, with health or without (a turret that only falls over)
	if ( amount > 0.0f && target.hasComponent<limen::NpcBehavior::State>() ) limen::NpcBehavior::hurt( target.as<limen::Object>(), amount, attacker );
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
float limen::damage::push( float amount, float most ) {
	constexpr float UNIT = 0.0254f; // (Source's units are inches)
	return std::min( std::abs( amount ) * 75.0f * 4.0f, 75.0f * most ) * UNIT;
}
size_t limen::damage::radius( const pod::Vector3f& center, float radius, float amount, uint32_t kind, size_t inflictor, size_t attacker, const limen::Entity* spared ) {
	if ( radius <= 0.0f || amount == 0.0f ) return 0;
	auto& world = limen::physics::getWorld();
	const pod::PhysicsBody* sparedBody = spared && spared->hasComponent<pod::PhysicsBody>() ? &spared->getComponent<pod::PhysicsBody>() : NULL;
	struct Hit { limen::Entity* entity; pod::PhysicsBody* body; float distance; pod::Vector3f middle; };
	limen::stl::vector<Hit> hits;
	for ( auto* body : world.bodies ) {
		if ( !body || !body->object || body->object == spared || body->collider.category == pod::Collider::CATEGORY_NONE ) continue;
		const bool moves = body->inverseMass > 0.0f, hurts = body->object->hasComponent<limen::HealthBehavior::State>();
		if ( !moves && !hurts ) continue;
		const auto& bounds = body->bounds;
		const pod::Vector3f nearest = { std::clamp( center.x, bounds.min.x, bounds.max.x ), std::clamp( center.y, bounds.min.y, bounds.max.y ), std::clamp( center.z, bounds.min.z, bounds.max.z ) };
		const float distance = limen::vector::norm( nearest - center );
		if ( distance >= radius ) continue;
		// seen from the centre: nothing else before its middle
		const pod::Vector3f middle = ( bounds.min + bounds.max ) * 0.5f;
		const pod::Vector3f toward = middle - center;
		const float far = limen::vector::norm( toward );
		if ( far > 1.0e-4f ) {
			pod::Ray ray; ray.origin = center; ray.direction = toward / far;
			const auto query = limen::physics::rayCast( ray, world, sparedBody, far );
			if ( query.hit && query.body && query.body != body && query.body->object != body->object && query.contact.penetration < far ) continue;
		}
		hits.push_back( { body->object, body, distance, middle } );
	}
	size_t took = 0;
	limen::stl::vector<limen::Entity*> hurt;
	for ( auto& hit : hits ) {
		const float given = amount * ( 1.0f - hit.distance / radius );
		if ( hit.body->inverseMass > 0.0f ) {
			pod::Vector3f away = hit.middle - center;
			const float length = limen::vector::norm( away );
			away = length > 1.0e-4f ? away / length : pod::Vector3f{ 0, 1, 0 };
			limen::physics::applyImpulse( *hit.body, away * limen::damage::push( given ) );
		}
		if ( std::find( hurt.begin(), hurt.end(), hit.entity ) != hurt.end() ) continue;
		hurt.emplace_back( hit.entity );
		took += apply( *hit.entity, given, kind, inflictor, attacker ) ? 1 : 0;
		hit.entity->as<limen::Object>().wake();
	}
	return took;
}
