#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>

bool impl::sphereSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, SPHERE );

	auto delta = impl::getPosition( b ) - impl::getPosition( a );
	const float radiusA = impl::radiusOf( a );
	float r = radiusA + impl::radiusOf( b );

	float dist2 = limen::vector::magnitude( delta );
	if ( dist2 > r * r ) return false;
	float dist = std::sqrt( dist2 );

	float penetration = r - dist;
	auto normal = impl::normalizeDelta( delta, dist );
	auto contact = impl::getPosition( a ) + (normal * radiusA);

	manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
	return true;
}
bool impl::sphereAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, AABB );

	const auto& sphere = a;
	const auto& aabb = b;

	auto center = impl::getPosition( sphere );
	float r = impl::radiusOf( sphere );

	auto& bounds = aabb.bounds;
	auto closest = pod::Vector3f{
		std::max(bounds.min.x, std::min(center.x, bounds.max.x)),
		std::max(bounds.min.y, std::min(center.y, bounds.max.y)),
		std::max(bounds.min.z, std::min(center.z, bounds.max.z)),
	};

	auto delta = closest - center;
	float dist2 = limen::vector::magnitude( delta );
	if ( dist2 > r * r ) return false;
	float dist = std::sqrt( dist2 );

	// center inside the box has no closest point, leave through the nearest face
	if ( dist < EPS ) {
		float minDist = FLT_MAX;
		pod::Vector3f out = {};
		for ( int axis = 0; axis < 3; ++axis ) {
			float toMax = bounds.max[axis] - center[axis], toMin = center[axis] - bounds.min[axis];
			if ( toMax < minDist ) { minDist = toMax; out = {}; out[axis] = 1.0f; }
			if ( toMin < minDist ) { minDist = toMin; out = {}; out[axis] = -1.0f; }
		}
		auto normal = -out;
		float penetration = r + minDist;
		manifold.points.emplace_back(pod::Contact{ center + normal * ( ( r - minDist ) * 0.5f ), normal, penetration });
		return true;
	}

	float penetration = r - dist;
	auto normal = impl::normalizeDelta( delta, dist );
	auto contact = center + normal * r;
	
	manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
	return true;
}
bool impl::sphereObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, OBB );
	REVERSE_COLLIDER( a, b, impl::obbSphere );
}
bool impl::spherePlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, PLANE );
	REVERSE_COLLIDER( a, b, impl::planeSphere );
}
bool impl::sphereCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, CAPSULE );
	REVERSE_COLLIDER( a, b, impl::capsuleSphere );
}
bool impl::sphereMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, MESH );
	REVERSE_COLLIDER( a, b, impl::meshSphere );
}
bool impl::sphereHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( SPHERE, CONVEX_HULL );
	REVERSE_COLLIDER( a, b, impl::hullSphere );
}

void impl::drawSphere( const pod::PhysicsBody& body ) {
	const pod::Sphere sphere = { impl::radiusOf( body ) };
	auto transform = impl::getTransform(body);
#if 1
	limen::debug::drawShape( sphere, transform );
#else
	const int segments = 16;
	const float angleIncrement = (2.0f * M_PI) / segments;
	for ( auto i = 0; i < segments; ++i ) {
		float theta1 = i * angleIncrement;
		float theta2 = (i + 1) * angleIncrement;

		float c1 = std::cos(theta1) * sphere.radius;
		float s1 = std::sin(theta1) * sphere.radius;
		float c2 = std::cos(theta2) * sphere.radius;
		float s2 = std::sin(theta2) * sphere.radius;

		pod::Vector3f xy1 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{c1, s1, 0.0f});
		pod::Vector3f xy2 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{c2, s2, 0.0f});

		pod::Vector3f xz1 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{c1, 0.0f, s1});
		pod::Vector3f xz2 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{c2, 0.0f, s2});

		pod::Vector3f yz1 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c1, s1});
		pod::Vector3f yz2 = limen::quaternion::rotate(transform.orientation, pod::Vector3f{0.0f, c2, s2});

		limen::debug::drawLine( transform.position + xy1, transform.position + xy2 );
		limen::debug::drawLine( transform.position + xz1, transform.position + xz2 );
		limen::debug::drawLine( transform.position + yz1, transform.position + yz2 );
	}
#endif
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const pod::Sphere& sphere ) {
	body.collider.type = pod::ShapeType::SPHERE;
	body.collider.sphere = sphere;
	limen::physics::update( body );
	return body;
}