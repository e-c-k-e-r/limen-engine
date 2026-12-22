#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>

bool impl::planeAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, AABB );

	const auto& plane = a;
	const auto& aabb = b;

	auto normal = limen::vector::normalize( plane.collider.plane.normal );
	float offset = plane.collider.plane.offset;

	// every corner behind the plane is a contact (see obbPlane): a box lying flat is four of them
	for ( int i = 0; i < 8; ++i ) {
		pod::Vector3f corner = { ( i & 1 ) ? aabb.bounds.max.x : aabb.bounds.min.x, ( i & 2 ) ? aabb.bounds.max.y : aabb.bounds.min.y, ( i & 4 ) ? aabb.bounds.max.z : aabb.bounds.min.z };
		float d = limen::vector::dot( normal, corner ) - offset;
		if ( d > 0.0f ) continue;
		manifold.points.emplace_back(pod::Contact{ corner - normal * ( d * 0.5f ), normal, -d });
	}
	return !manifold.points.empty();
}
bool impl::planeObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, OBB );
	REVERSE_COLLIDER( a, b, impl::obbPlane );
}
bool impl::planeSphere(const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold) {
	ASSERT_COLLIDER_TYPES(PLANE, SPHERE);

	const auto& plane = a;
	const auto& sphere = b;

	auto& normal = plane.collider.plane.normal;
	float offset = plane.collider.plane.offset;
	
	auto center = impl::getPosition( sphere );
	float r = impl::radiusOf( sphere );

	float dist = limen::vector::dot( normal, center ) - offset;
	if ( dist > r ) return false;

	float penetration = r - dist;
	auto contact = center - normal * r;

	manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
	return true;
}
bool impl::planePlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, PLANE );
	return false;
}
bool impl::planeCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, CAPSULE );
	REVERSE_COLLIDER( a, b, impl::capsulePlane );
}
bool impl::planeMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, MESH );
	REVERSE_COLLIDER( a, b, impl::meshPlane );
}
bool impl::planeHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( PLANE, CONVEX_HULL );
	REVERSE_COLLIDER( a, b, impl::hullPlane );
}

void impl::drawPlane( const pod::PhysicsBody& body ) {
	const auto& plane = body.collider.plane;
	auto transform = impl::getTransform(body);

#if 1
	limen::debug::drawShape( plane, transform );
#else
	pod::Vector3f right = limen::quaternion::rotate(transform.orientation, pod::Vector3f{1, 0, 0});
	pod::Vector3f forward = limen::quaternion::rotate(transform.orientation, pod::Vector3f{0, 0, 1});

	float size = 10.0f;
	pod::Vector3f p0 = transform.position + (right * size) + (forward * size);
	pod::Vector3f p1 = transform.position - (right * size) + (forward * size);
	pod::Vector3f p2 = transform.position - (right * size) - (forward * size);
	pod::Vector3f p3 = transform.position + (right * size) - (forward * size);

	limen::debug::drawLine( p0, p1 );
	limen::debug::drawLine( p1, p2 );
	limen::debug::drawLine( p2, p3 );
	limen::debug::drawLine( p3, p0 );

	limen::debug::drawLine( p0, p2 );
	limen::debug::drawLine( p1, p3 );
#endif
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const pod::Plane& plane ) {
	body.collider.type = pod::ShapeType::PLANE;
	body.collider.plane = plane;
	float length = std::sqrt( limen::vector::dot( plane.normal, plane.normal ) );
	if ( length > 0.0f && std::fabs( length - 1.0f ) > 1.0e-6f ) {
		body.collider.plane.normal = plane.normal / length;
		body.collider.plane.offset = plane.offset / length;
	}
	limen::physics::update( body );
	return body;
}