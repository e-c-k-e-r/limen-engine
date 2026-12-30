#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>

namespace impl {
	bool triangleGeneric( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
		const auto& tri = a;
		const auto& body = b;

		pod::Simplex simplex;
		if ( !impl::gjk( tri, body, simplex ) ) return false;
		auto result = impl::epa( tri, body, simplex );
		if ( !impl::generateClippingManifold( tri, body, result, manifold ) ) return false;
		return true;
	}
	
	bool triangleGeneric( const pod::TriangleWithNormal& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
		auto tri = impl::physicsBodyTriView( a );
		const auto& body = b;

		return triangleGeneric( tri, body, manifold );
	}

	bool triangleBox( const pod::TriangleWithNormal& tri, const pod::OBB& box, const pod::Vector3f* axes, pod::Manifold& manifold ) {
		float minOverlap = FLT_MAX;
		pod::Vector3f bestAxis;

		if ( !impl::testSeparatingAxis( tri, box, tri.normal, axes, minOverlap, bestAxis ) ) return false;
		if ( !impl::testSeparatingAxis( tri, box, axes[0], axes, minOverlap, bestAxis ) ) return false;
		if ( !impl::testSeparatingAxis( tri, box, axes[1], axes, minOverlap, bestAxis ) ) return false;
		if ( !impl::testSeparatingAxis( tri, box, axes[2], axes, minOverlap, bestAxis ) ) return false;

		pod::Vector3f edges[3] = {
			tri.points[1] - tri.points[0],
			tri.points[2] - tri.points[1],
			tri.points[0] - tri.points[2]
		};
		for ( int i = 0; i < 3; i++ ) {
			for ( int j = 0; j < 3; j++ ) {
				auto axis = limen::vector::cross(edges[i], axes[j]);
				if ( !impl::testSeparatingAxis( tri, box, axis, axes, minOverlap, bestAxis ) ) return false;
			}
		}

		auto cT = impl::triangleCenter(tri);
		if ( limen::vector::dot( bestAxis, box.center - cT ) < 0.0f ) bestAxis = -bestAxis;

		int polyCount = 3;
		pod::Vector3f poly[12]; // 3 vertices + up to 6 clip planes
		poly[0] = tri.points[0];
		poly[1] = tri.points[1];
		poly[2] = tri.points[2];

		impl::clipPolygon( poly, polyCount, pod::Plane{  axes[0], box.extent.x + limen::vector::dot(axes[0], box.center) });
		impl::clipPolygon( poly, polyCount, pod::Plane{ -axes[0], box.extent.x - limen::vector::dot(axes[0], box.center) });
		impl::clipPolygon( poly, polyCount, pod::Plane{  axes[1], box.extent.y + limen::vector::dot(axes[1], box.center) });
		impl::clipPolygon( poly, polyCount, pod::Plane{ -axes[1], box.extent.y - limen::vector::dot(axes[1], box.center) });
		impl::clipPolygon( poly, polyCount, pod::Plane{  axes[2], box.extent.z + limen::vector::dot(axes[2], box.center) });
		impl::clipPolygon( poly, polyCount, pod::Plane{ -axes[2], box.extent.z - limen::vector::dot(axes[2], box.center) });

		if ( polyCount == 0 ) return false;

		pod::Vector3f boxSupport = box.center;

		boxSupport -= axes[0] * std::copysign(box.extent.x, limen::vector::dot(bestAxis, axes[0]));
		boxSupport -= axes[1] * std::copysign(box.extent.y, limen::vector::dot(bestAxis, axes[1]));
		boxSupport -= axes[2] * std::copysign(box.extent.z, limen::vector::dot(bestAxis, axes[2]));

		float referenceOffset = limen::vector::dot(bestAxis, boxSupport);

		for ( auto i = 0; i < polyCount; i++ ) {
			float penetration = limen::vector::dot(bestAxis, poly[i]) - referenceOffset;
			manifold.points.emplace_back( pod::Contact{ poly[i], bestAxis, penetration } );
		}

		return true;
	}
}

bool impl::triangleTriangle( const pod::TriangleWithNormal& a, const pod::TriangleWithNormal& b, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) {
		auto A = impl::physicsBodyTriView( a );
		auto B = impl::physicsBodyTriView( b );

		return impl::triangleGeneric( A, B, manifold );
	}

	size_t axesCount = 0;
	pod::Vector3f axes[14]; // 2 normals + 9 edge cross product
	axes[axesCount++] = impl::triangleNormal(a);
	axes[axesCount++] = impl::triangleNormal(b);

	for ( auto i = 0; i < 3; i++ ) {
		auto ea = a.points[(i+1)%3] - a.points[i];
		for ( auto j = 0; j < 3; j++ ) {
			auto eb = b.points[(j+1)%3] - b.points[j];
			auto axis = limen::vector::cross(ea, eb);
			auto mag2 = limen::vector::magnitude( axis );
			if ( mag2 > EPS2 ) axes[axesCount++] = axis / std::sqrt(mag2);
		}
	}

	// SAT test
	float minOverlap = FLT_MAX;
	pod::Vector3f bestAxis;

	for ( auto i = 0; i < axesCount; i++ ) {
		const auto& axis = axes[i];
		auto nA = limen::vector::normalize( axis );
		auto pA = pod::Vector3f{
			limen::vector::dot( a.points[0], nA ),
			limen::vector::dot( a.points[1], nA ),
			limen::vector::dot( a.points[2], nA )
		};

		auto pB = pod::Vector3f{
			limen::vector::dot( b.points[0], nA ),
			limen::vector::dot( b.points[1], nA ),
			limen::vector::dot( b.points[2], nA )
		};

		auto projA = pod::Vector2f{ limen::vector::min( pA ), limen::vector::max( pA ) };
		auto projB = pod::Vector2f{ limen::vector::min( pB ), limen::vector::max( pB ) };

		float overlap = std::min(projA.y, projB.y) - std::max(projA.x, projB.x);
		if ( overlap < 0 ) return false;

		if ( overlap < minOverlap ) {
			minOverlap = overlap;
			bestAxis = axis;
		}
	}

	if ( limen::vector::dot(bestAxis, impl::triangleCenter(b) - impl::triangleCenter(a)) < 0.0f ) bestAxis = -bestAxis;

	auto nA = impl::triangleNormal( a );
	auto nB = impl::triangleNormal( b );

	bool isAReference = std::abs( limen::vector::dot( bestAxis, nA ) ) >= std::abs( limen::vector::dot( bestAxis, nB ) );

	const auto& refTri = isAReference ? a : b;
	const auto& incTri = isAReference ? b : a;
	auto refNormal = impl::triangleNormal( refTri );

	int polyCount = 3;
	pod::Vector3f poly[12]; // 3 vertices + up to 3 clip planes
	poly[0] = incTri.points[0];
	poly[1] = incTri.points[1];
	poly[2] = incTri.points[2];

	for ( auto i = 0; i < 3; i++ ) {
		auto p0 = refTri.points[i];
		auto p1 = refTri.points[(i+1)%3];
		auto edge = p1 - p0;

		//auto edgeNormal = limen::vector::normalize( limen::vector::cross( refNormal, edge ) );
		auto edgeNormal = limen::vector::normalize( limen::vector::cross( edge, refNormal ) );
		impl::clipPolygon( poly, polyCount, pod::Plane{ edgeNormal, limen::vector::dot(edgeNormal, p0) } );
		if ( polyCount == 0 ) return false;
	}

	float refOffset = limen::vector::dot(bestAxis, refTri.points[0]);

	// build manifold
	for ( auto i = 0; i < polyCount; i++ ) {
	#if 1
		float pointProj = limen::vector::dot(bestAxis, poly[i]);
		float penetration = isAReference ? (pointProj - refOffset) : (refOffset - pointProj);
	#else
		float penetration = limen::vector::dot(refNormal, refTri.points[0]) - limen::vector::dot(poly[i], refNormal);
	#endif

		manifold.points.emplace_back(pod::Contact{ poly[i], bestAxis, penetration });
	}

	return ( polyCount > 0 );
}

bool impl::triangleAabb( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( tri, body, manifold );

	auto box = impl::aabbToObb( body.bounds );
	pod::Vector3f axes[3];
	impl::boxAxes( axes );

	return impl::triangleBox( tri, box, axes, manifold );
}
bool impl::triangleObb( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( tri, body, manifold );

	auto transform = impl::getTransform( body );
	auto box = impl::worldObb( body.collider.obb, transform );

	pod::Vector3f axes[3];
	impl::boxAxes( axes, transform );

	return impl::triangleBox( tri, box, axes, manifold );
}
bool impl::triangleSphere( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( tri, body, manifold );

	const auto& sphere = body;

	float r = impl::radiusOf( sphere );
	auto center = impl::getPosition( sphere );
	auto closest = impl::closestPointOnTriangle( center, tri.points[0], tri.points[1], tri.points[2] );

	if ( !limen::vector::isValid( closest ) ) return false;

	// to-do: derive proper delta
	auto delta = center - closest;
	float dist2 = limen::vector::magnitude( delta );
	if ( dist2 > r * r ) return false;
	float dist = std::sqrt(dist2);

	auto triNormal = impl::triangleNormal( tri );
	if ( limen::vector::dot( triNormal, delta ) < 0.0f ) triNormal = -triNormal; // (its face toward the sphere, however it is wound)
	auto normal = ( dist > EPS ) ? ( delta / dist ) : triNormal;
	float penetration = r - dist;
	if ( limen::vector::dot( normal, triNormal ) > 0.98f ) normal = triNormal;
	// (where they meet: midway through their overlap, at the triangle, not midway to the sphere's middle: what is past a portal's plane is told by it)
	auto contact = closest - normal * ( penetration * 0.5f );

#if REORIENT_NORMALS_ON_CONTACT
	if ( limen::vector::dot( normal, delta ) < 0.0f ) normal = -normal;
#endif

	manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
	return true;
}
bool impl::trianglePlane( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( tri, body, manifold );

	const auto& plane = body;
	auto normal = plane.collider.plane.normal;
	float d = plane.collider.plane.offset;

	bool hit = false;
	pod::Vector3f dist;
	FOR_EACH(3, {
		dist[i] = limen::vector::dot(normal, tri.points[i] ) - d;
	});

	// completely on one side
	bool allAbove = ( dist.x >  EPS && dist.y >  EPS && dist.z >  EPS );
	bool allBelow = ( dist.x < -EPS && dist.y < -EPS && dist.z < -EPS );
	if ( allAbove )
		return hit;

	if ( allBelow ) {
		hit = true;
		FOR_EACH(3, {
			float penetration = -dist[i];
			manifold.points.emplace_back(pod::Contact{tri.points[i], normal, -dist[i]});
		});
		return hit;
	}

	// points touching plane
	for ( auto i = 0; i < 3; i++ )
		if ( fabs( dist[i] ) <= EPS ) {
			hit = true;
			manifold.points.emplace_back(pod::Contact{ tri.points[i], normal, 0.0f });
		}

	// edges that cross plane
	for ( auto i = 0; i < 3; i++ ) {
		auto j = (i + 1) % 3;
		if ( ( dist[i] > 0 && dist[j] < 0 ) || ( dist[i] < 0 && dist[j] > 0 ) ) {
			hit = true;
			float t = dist[i] / ( dist[i] - dist[j] );
			auto contact = tri.points[i] + ( tri.points[j] - tri.points[i] ) * t;
			float penetration = -std::min( dist[i], dist[j] );
			manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
		}
	}
	return hit;
}
bool impl::triangleCapsule( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( tri, body, manifold );

	const auto& capsule = body;

	float r = impl::radiusOf( capsule );
	auto [ p1, p2 ] = impl::getCapsuleSegment( capsule );
	auto bounds = impl::computeSegmentAABB( p1, p2, r );

	// to-do: derive proper delta
	pod::Vector3f closestSeg = {}, closest = {};
	float dist2 = impl::segmentTriangleDistanceSq( p1, p2, tri, closestSeg, closest );

	if ( !limen::vector::isValid( closest ) ) return false;
	if ( dist2 > r * r ) return false;
	float dist = std::sqrt( dist2 );
	auto delta = ( closestSeg - closest );

	auto triNormal = impl::triangleNormal( tri );
	pod::Vector3f normal;
	float penetration;
	if ( dist > EPS ) {
		normal = delta / dist;
		penetration = r - dist;
		if ( limen::vector::dot( normal, triNormal ) > 0.98f ) normal = triNormal;
	} else {
		// axis goes through the triangle, closest points say nothing of direction
		float d1 = limen::vector::dot( p1 - tri.points[0], triNormal );
		float d2 = limen::vector::dot( p2 - tri.points[0], triNormal );
		float out = r - std::min( d1, d2 );
		float through = r + std::max( d1, d2 );
		if ( out <= through ) { normal = triNormal; penetration = out; }
		else { normal = -triNormal; penetration = through; }
	}

#if REORIENT_NORMALS_ON_CONTACT
	if ( limen::vector::dot( normal, delta ) < 0.0f ) normal = -normal;
#endif
	auto contact = closest - normal * (penetration * 0.5f);

	manifold.points.emplace_back(pod::Contact{ contact, normal, penetration });
	return true;
}
bool impl::triangleHull( const pod::TriangleWithNormal& tri, const pod::PhysicsBody& body, pod::Manifold& manifold ) {
	auto triView = impl::physicsBodyTriView( tri );

	return impl::triangleHull( triView, body, manifold );
}

bool impl::triangleTriangle( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, TRIANGLE );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::triangleTriangle( a.collider.triangle, b.collider.triangle, manifold );
}
bool impl::triangleAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, AABB );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::triangleAabb( a.collider.triangle, b, manifold );
}
bool impl::triangleObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, OBB );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::triangleObb( a.collider.triangle, b, manifold );
}
bool impl::triangleSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, SPHERE );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::triangleSphere( a.collider.triangle, b, manifold );
}
bool impl::trianglePlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, PLANE );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::trianglePlane( a.collider.triangle, b, manifold );
}
bool impl::triangleCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, CAPSULE );
	if ( limen::physics::settings.useGjk ) return impl::triangleGeneric( a, b, manifold );
	return impl::triangleCapsule( a.collider.triangle, b, manifold );
}
bool impl::triangleHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( TRIANGLE, CONVEX_HULL );
	const auto& tri = a;
	const auto& hull = b;

	pod::Simplex simplex;
	if ( !impl::gjk( tri, hull, simplex ) ) return false;
	auto result = impl::epa( tri, hull, simplex );
	if ( !impl::generateClippingManifold( tri, hull, result, manifold ) ) return false;
	return true;
}

void impl::drawTriangle( const pod::PhysicsBody& body ) {
	const auto& tri = body.collider.triangle;
	auto transform = impl::getTransform(body);
#if 1
	limen::debug::drawShape( tri, transform );
#else
	auto v0 = impl::apply( transform, tri.points[0] );
	auto v1 = impl::apply( transform, tri.points[1] );
	auto v2 = impl::apply( transform, tri.points[2] );

	limen::debug::drawLine( v0, v1 );
	limen::debug::drawLine( v1, v2 );
	limen::debug::drawLine( v2, v0 );
#endif
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const pod::TriangleWithNormal& tri ) {
	body.collider.type = pod::ShapeType::TRIANGLE;
	body.collider.triangle = tri;
	if ( limen::vector::magnitude( body.collider.triangle.normal ) < 0.001f ) {
		body.collider.triangle.normal = impl::triangleNormal( (const pod::Triangle&) tri );
	}
	limen::physics::update( body );
	return body;
}