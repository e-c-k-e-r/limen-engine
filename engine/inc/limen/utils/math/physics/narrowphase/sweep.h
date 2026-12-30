#pragma once

#include "../structs.h"

namespace impl {
	// the distance between two convex shapes (GJK): each its support, the second's at its own place, the first's moved by `shift`; their cores'
	// (a radius kept apart: a sphere's centre, a capsule's segment), the normal out of the second toward the first, the point on the second.
	// `overlap`: the cores meet (no normal)
	struct Separation { bool overlap = false; float distance = 0.0f; pod::Vector3f normal = {}, onB = {}; };
	struct Core {
		pod::Vector3f points[3] = {}; // a point, a segment, a triangle; else `body`'s support
		uint8_t count = 0;
		const pod::PhysicsBody* body = NULL;
		float radius = 0.0f;
		pod::Vector3f support( const pod::Vector3f& dir ) const;
		pod::Vector3f any() const;
	};
	Core coreOf( const pod::PhysicsBody& body );
	Core coreOf( const pod::Triangle& triangle );
	Separation separation( const Core& a, const pod::Vector3f& shift, const Core& b );
}

namespace limen {
	namespace physics {
		// `shape` (a body: its collider where it is, moved by `start` first) moved along `motion`: the first of the world's bodies of `mask` (not itself,
		// nor what it never meets: its group's passed, spared) it meets on the way, as a ray's query: the body, how far along it got (penetration,
		// metres), the contact's point on what it met and its normal out of that toward the shape, featureA a mesh's triangle. It stops `skin` short.
		// What it starts against and moves into is met at 0; what it starts against and moves along or out of is not, nor what it starts deep in
		// (their cores meet: it is let out). An opening it is in is a hole, its lining there, as for a ray
		pod::RayQuery LIMEN_API sweep( const pod::PhysicsBody& shape, const pod::Vector3f& start, const pod::Vector3f& motion, const limen::physics::World&, uint32_t mask = pod::Collider::MASK_PHYSICAL, float skin = 0.0f, bool (*meets)( const pod::PhysicsBody& ) = NULL );
	}
}
