#pragma once

#include "../structs.h"

namespace impl {
	bool rayTriangleIntersect( const pod::Ray& ray, const pod::Triangle& tri, float& t, float& u, float& v );
	bool rayAabbIntersect( const pod::Ray& ray, const pod::AABB& box, float& tMin, float& tMax );
	bool rayAabbIntersect( const pod::Ray& ray, const pod::qAABB& qbox, const pod::AABB& root, float& tMin, float& tMax );

	bool rayAabb( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool rayObb( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool raySphere( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool rayPlane( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool rayCapsule( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool rayMesh( const pod::Ray& r, const pod::PhysicsBody& body, pod::RayQuery& rayHit );
	bool rayHull( const pod::Ray& r, const pod::PhysicsBody& body, pod::RayQuery& rayHit );

	void drawRay( const pod::Ray& r, const pod::RayQuery& query );
}

namespace limen {
	namespace physics {
		pod::RayQuery LIMEN_API rayCast( const pod::Ray&, const pod::PhysicsBody&, float = FLT_MAX, uint32_t mask = pod::Collider::MASK_PHYSICAL );
		pod::RayQuery LIMEN_API rayCast( const pod::Ray&, const limen::physics::World&, float = FLT_MAX, uint32_t mask = pod::Collider::MASK_PHYSICAL );
		pod::RayQuery LIMEN_API rayCast( const pod::Ray&, const limen::physics::World&, const pod::PhysicsBody*, float = FLT_MAX, uint32_t mask = pod::Collider::MASK_PHYSICAL );
		// as it, meeting only the bodies `meets` takes (a portal's fit: the world's brushes, not the models standing on them); NULL: all
		pod::RayQuery LIMEN_API rayCast( const pod::Ray&, const limen::physics::World&, const pod::PhysicsBody*, float, uint32_t mask, bool (*meets)( const pod::PhysicsBody& ) );
		// a ray stops at an opening it goes into (pod::Portal) with nothing met; this one goes on out of its partner, up to `passes` portals: what it
		// meets where it is (its contact's point and normal), the whole way's length (its penetration), and the last stretch's ray in `last`
		pod::RayQuery LIMEN_API rayCastThrough( const pod::Ray&, const limen::physics::World&, const pod::PhysicsBody* = NULL, float = FLT_MAX, uint32_t mask = pod::Collider::MASK_PHYSICAL, pod::Ray* last = NULL, uint32_t passes = 8 );

		float LIMEN_API occlusion( const pod::Vector3f& to, const pod::Vector3f& from );
		limen::stl::string LIMEN_API getRayMaterialName( const pod::RayQuery& query );
		pod::AcousticBounce LIMEN_API acousticReflection( const pod::Vector3f& sourcePos, const pod::Vector3f& rayDirection, const pod::Vector3f& listenerPos, float maxDistance );
	}
}