#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>

namespace {
	float extentOf( const pod::OBB& box, int axis ) { return axis == 0 ? box.extent.x : ( axis == 1 ? box.extent.y : box.extent.z ); }

	// keeps what is on the inner side of a plane: dot(normal, p) <= offset
	int clipToPlane( const pod::Vector3f* in, int count, const pod::Vector3f& normal, float offset, pod::Vector3f* out ) {
		int outCount = 0;
		for ( int i = 0; i < count; ++i ) {
			const auto& a = in[i];
			const auto& b = in[(i + 1) % count];
			float da = limen::vector::dot( normal, a ) - offset;
			float db = limen::vector::dot( normal, b ) - offset;
			if ( da <= 0.0f ) out[outCount++] = a;
			if ( ( da < 0.0f && db > 0.0f ) || ( da > 0.0f && db < 0.0f ) ) out[outCount++] = a + ( b - a ) * ( da / ( da - db ) );
		}
		return outCount;
	}
}

namespace impl {
	// two oriented boxes in world space: SAT face manifold (clipped) or one edge-edge point, normal A to B
	bool boxBox( const pod::OBB& boxA, const pod::OBB& boxB, const pod::Vector3f* axesA, const pod::Vector3f* axesB, pod::Manifold& manifold ) {
		const pod::Vector3f delta = boxB.center - boxA.center;
		auto overlapOn = [&]( const pod::Vector3f& axis ) -> float {
			return impl::projectExtents( boxA, axis, axesA ) + impl::projectExtents( boxB, axis, axesB ) - std::fabs( limen::vector::dot( delta, axis ) );
		};

		enum { FACE_A, FACE_B, EDGES } type = FACE_A;
		int index = 0, indexB = 0;
		float best = FLT_MAX;
		pod::Vector3f bestAxis = axesA[0];

		for ( int i = 0; i < 3; ++i ) {
			float o = overlapOn( axesA[i] );
			if ( o < 0.0f ) return false;
			if ( o < best ) { best = o; type = FACE_A; index = i; bestAxis = axesA[i]; }
		}
		for ( int i = 0; i < 3; ++i ) {
			float o = overlapOn( axesB[i] );
			if ( o < 0.0f ) return false;
			if ( o < best - 1.0e-4f ) { best = o; type = FACE_B; index = i; bestAxis = axesB[i]; }
		}
		const float bestFace = best;
		for ( int i = 0; i < 3; ++i ) for ( int j = 0; j < 3; ++j ) {
			auto axis = limen::vector::cross( axesA[i], axesB[j] );
			float length2 = limen::vector::magnitude( axis );
			if ( length2 < 1.0e-6f ) continue; // parallel edges
			axis = axis / std::sqrt( length2 );
			float o = overlapOn( axis );
			if ( o < 0.0f ) return false;
			if ( o < bestFace * 0.95f - 0.005f && o < best ) { best = o; type = EDGES; index = i; indexB = j; bestAxis = axis; }
		}

		// from A to B
		const pod::Vector3f n = limen::vector::dot( bestAxis, delta ) < 0.0f ? -bestAxis : bestAxis;

		if ( type == EDGES ) {
			pod::Vector3f pA = boxA.center, pB = boxB.center;
			for ( int k = 0; k < 3; ++k ) {
				if ( k != index ) pA += axesA[k] * ( extentOf( boxA, k ) * ( limen::vector::dot( axesA[k], n ) > 0.0f ? 1.0f : -1.0f ) );
				if ( k != indexB ) pB += axesB[k] * ( extentOf( boxB, k ) * ( limen::vector::dot( axesB[k], n ) > 0.0f ? -1.0f : 1.0f ) );
			}
			const auto& dA = axesA[index];
			const auto& dB = axesB[indexB];
			auto r = pA - pB;
			float b = limen::vector::dot( dA, dB ), c = limen::vector::dot( dA, r ), f = limen::vector::dot( dB, r );
			float denominator = 1.0f - b * b;
			float sA = denominator > 1.0e-6f ? ( b * f - c ) / denominator : 0.0f;
			float sB = denominator > 1.0e-6f ? ( f - b * c ) / denominator : f;
			manifold.points.emplace_back( pod::Contact{ ( ( pA + dA * sA ) + ( pB + dB * sB ) ) * 0.5f, n, best } );
			return true;
		}

		const bool refIsA = type == FACE_A;
		const pod::OBB& ref = refIsA ? boxA : boxB;
		const pod::OBB& inc = refIsA ? boxB : boxA;
		const pod::Vector3f* refAxes = refIsA ? axesA : axesB;
		const pod::Vector3f* incAxes = refIsA ? axesB : axesA;
		const pod::Vector3f refNormal = refIsA ? n : -n;

		// the face of the other box that is most against it
		int incIndex = 0;
		float mostAligned = 0.0f;
		for ( int k = 0; k < 3; ++k ) {
			float d = std::fabs( limen::vector::dot( incAxes[k], refNormal ) );
			if ( d > mostAligned ) { mostAligned = d; incIndex = k; }
		}
		const pod::Vector3f incNormal = limen::vector::dot( incAxes[incIndex], refNormal ) > 0.0f ? -incAxes[incIndex] : incAxes[incIndex];
		const pod::Vector3f incCenter = inc.center + incNormal * extentOf( inc, incIndex );
		const int u = ( incIndex + 1 ) % 3, v = ( incIndex + 2 ) % 3;
		pod::Vector3f bufferA[16], bufferB[16];
		bufferA[0] = incCenter + incAxes[u] * extentOf( inc, u ) + incAxes[v] * extentOf( inc, v );
		bufferA[1] = incCenter - incAxes[u] * extentOf( inc, u ) + incAxes[v] * extentOf( inc, v );
		bufferA[2] = incCenter - incAxes[u] * extentOf( inc, u ) - incAxes[v] * extentOf( inc, v );
		bufferA[3] = incCenter + incAxes[u] * extentOf( inc, u ) - incAxes[v] * extentOf( inc, v );
		int count = 4;

		// clipped to the sides of the reference face
		const int s1 = ( index + 1 ) % 3, s2 = ( index + 2 ) % 3;
		count = clipToPlane( bufferA, count, refAxes[s1], extentOf( ref, s1 ) + limen::vector::dot( refAxes[s1], ref.center ), bufferB );
		if ( count > 0 ) count = clipToPlane( bufferB, count, -refAxes[s1], extentOf( ref, s1 ) - limen::vector::dot( refAxes[s1], ref.center ), bufferA );
		if ( count > 0 ) count = clipToPlane( bufferA, count, refAxes[s2], extentOf( ref, s2 ) + limen::vector::dot( refAxes[s2], ref.center ), bufferB );
		if ( count > 0 ) count = clipToPlane( bufferB, count, -refAxes[s2], extentOf( ref, s2 ) - limen::vector::dot( refAxes[s2], ref.center ), bufferA );

		// whatever is behind the reference face is in contact with it
		const float refOffset = limen::vector::dot( refNormal, ref.center ) + extentOf( ref, index );
		for ( int i = 0; i < count; ++i ) {
			float depth = refOffset - limen::vector::dot( refNormal, bufferA[i] );
			if ( depth < -1.0e-4f ) continue;
			depth = std::max( depth, 0.0f );
			manifold.points.emplace_back( pod::Contact{ bufferA[i] + refNormal * ( depth * 0.5f ), n, depth } );
		}
		if ( manifold.points.empty() ) { // only for a sliver of an overlap
			manifold.points.emplace_back( pod::Contact{ boxA.center + n * impl::projectExtents( boxA, n, axesA ), n, best } );
		}
		return true;
	}
}

bool impl::obbObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, OBB );

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto boxA = impl::worldObb( a.collider.obb, tA );
	auto boxB = impl::worldObb( b.collider.obb, tB );

	pod::Vector3f axesA[3];
	pod::Vector3f axesB[3];
	impl::boxAxes( axesA, tA );
	impl::boxAxes( axesB, tB );

	return impl::boxBox( boxA, boxB, axesA, axesB, manifold );
}


bool impl::obbAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, AABB );

	auto tA = impl::getTransform( a );

	auto boxA = impl::worldObb( a.collider.obb, tA );
	auto boxB = impl::aabbToObb( b.bounds );

	pod::Vector3f axesA[3];
	pod::Vector3f axesB[3];
	impl::boxAxes( axesA, tA );
	impl::boxAxes( axesB );

	return impl::boxBox( boxA, boxB, axesA, axesB, manifold );
}

bool impl::obbSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, SPHERE );

	auto tA = impl::getTransform( a );
	// in the box's frame, turned back but scaled
	auto box = impl::scaledObb( a.collider.obb, tA.scale );
	auto turned = tA;
	turned.scale = { 1, 1, 1 };

	auto sphereCenter = impl::getPosition( b );
	float radius = impl::radiusOf( b );

	// local point minus the local center, not the world center
	auto localP = impl::applyInverse( turned, sphereCenter ) - box.center;
	auto closestLocal = limen::vector::clamp( localP, -box.extent, box.extent );

	auto deltaLocal = localP - closestLocal;
	float distSq = limen::vector::dot( deltaLocal, deltaLocal );

	if ( distSq > radius * radius ) return false;

	auto closestWorld = impl::apply( turned, closestLocal + box.center );
	float dist = std::sqrt( distSq );

	pod::Vector3f normal;
	float penetration;

	if ( dist < EPS ) {
		float minDist = FLT_MAX;
		int axis = 0;
		float sign = 1.0f;

		FOR_EACH(3, {
			float distToMax = box.extent[i] - localP[i];
			float distToMin = localP[i] - (-box.extent[i]);
			if (distToMax < minDist) { minDist = distToMax; axis = i; sign = 1.0f; }
			if (distToMin < minDist) { minDist = distToMin; axis = i; sign = -1.0f; }
		});

		pod::Vector3f localNormal = {0,0,0};
		localNormal[axis] = sign;
		normal = limen::quaternion::rotate( tA.orientation, localNormal );
		penetration = radius + minDist;
	} else {
		normal = limen::quaternion::rotate( tA.orientation, deltaLocal / dist );
		penetration = radius - dist;
	}

	manifold.points.emplace_back( pod::Contact{ closestWorld, normal, penetration } );
	return true;
}
bool impl::obbPlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, PLANE );

	auto tA = impl::getTransform( a );
	auto box = impl::worldObb( a.collider.obb, tA );

	pod::Vector3f axesA[3];
	impl::boxAxes( axesA, tA );

	pod::Vector3f normal = b.collider.plane.normal;
	float offset = b.collider.plane.offset;

	// every corner behind the plane is a contact, a flat box rests on four
	for ( int sx = -1; sx <= 1; sx += 2 ) for ( int sy = -1; sy <= 1; sy += 2 ) for ( int sz = -1; sz <= 1; sz += 2 ) {
		auto corner = box.center + axesA[0] * ( box.extent.x * sx ) + axesA[1] * ( box.extent.y * sy ) + axesA[2] * ( box.extent.z * sz );
		float d = limen::vector::dot( normal, corner ) - offset;
		if ( d > 0.0f ) continue;
		manifold.points.emplace_back( pod::Contact{ corner - normal * ( d * 0.5f ), -normal, -d } );
	}
	return !manifold.points.empty();

}
bool impl::obbCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, CAPSULE );

	auto tA = impl::getTransform( a );
	auto box = impl::worldObb( a.collider.obb, tA );

	pod::Vector3f axesA[3];
	impl::boxAxes( axesA, tA );

	auto [p1, p2] = impl::getCapsuleSegment( b );

	pod::Vector3f cB = (p1 + p2) * 0.5f;

	pod::Vector3f segmentHalf = (p2 - p1) * 0.5f;
	float halfHeight = limen::vector::norm(segmentHalf);

	pod::Vector3f capAxis = (halfHeight > EPS2) ? (segmentHalf / halfHeight) : pod::Vector3f{0, 1, 0};

	float radius = impl::radiusOf( b );

	float minOverlap = FLT_MAX;
	pod::Vector3f bestAxis;

	auto testAxis = [&](const pod::Vector3f& axis) -> bool {
		float mag2 = limen::vector::magnitude(axis);
		if ( mag2 < EPS2 ) return true;
		pod::Vector3f n = axis / std::sqrt( mag2 );

		float pA = limen::vector::dot(box.center, n);
		float rA = impl::projectExtents( box, n, axesA );
		float pB = limen::vector::dot(cB, n);

		float rB = std::fabs(limen::vector::dot(segmentHalf, n)) + radius;

		float dist = std::fabs(pB - pA);
		float overlap = (rA + rB) - dist;

		if ( overlap < 0 ) return false;

		if ( overlap < minOverlap ) {
			minOverlap = overlap;
			bestAxis = n;
		}
		return true;
	};

	// its segment's nearest point to the box (the distance from a point along a line to a convex set is convex along it: searched by thirds):
	// apart by more than its radius, they do not meet; apart at all, they meet there, along the way between (a capsule's round end over a box's
	// edge rolls over it, as a portal's lining's under an opening a hair over the floor, where the axes alone have it stand in the air past the
	// edge); its segment in the box, by the axes
	const auto nearest = [&]( const pod::Vector3f& point, pod::Vector3f& onBox ) {
		const pod::Vector3f d = point - box.center;
		onBox = box.center;
		for ( int i = 0; i < 3; ++i ) onBox += axesA[i] * std::clamp( limen::vector::dot( d, axesA[i] ), -box.extent[i], box.extent[i] );
		return limen::vector::magnitude( point - onBox );
	};
	const auto along = [&]( float t ) { return p1 + ( p2 - p1 ) * t; };
	float lo = 0.0f, hi = 1.0f;
	pod::Vector3f scratch;
	for ( int k = 0; k < 40 && hi - lo > 1.0e-5f; ++k ) {
		const float a = lo + ( hi - lo ) / 3.0f, b = hi - ( hi - lo ) / 3.0f;
		if ( nearest( along( a ), scratch ) <= nearest( along( b ), scratch ) ) hi = b; else lo = a;
	}
	const float tNear = ( lo + hi ) * 0.5f;
	pod::Vector3f onBox;
	const float apart2 = nearest( along( tNear ), onBox );
	if ( apart2 > radius * radius ) return false;
	if ( apart2 > EPS2 ) {
		// (each end within its radius, as near as each other: lying along a face, held at both)
		const auto contactAt = [&]( float t ) {
			pod::Vector3f onIt;
			const pod::Vector3f point = along( t );
			const float apart = std::sqrt( std::max( nearest( point, onIt ), EPS2 ) );
			const pod::Vector3f n = ( point - onIt ) / apart;
			const float overlap = radius - apart;
			manifold.points.emplace_back( pod::Contact{ point - n * ( radius - overlap * 0.5f ), n, overlap } );
		};
		pod::Vector3f box1, box2;
		const float end1 = nearest( p1, box1 ), end2 = nearest( p2, box2 );
		if ( halfHeight > EPS2 && end1 <= radius * radius && end2 <= radius * radius && std::fabs( std::sqrt( end1 ) - std::sqrt( end2 ) ) < 0.01f ) { contactAt( 0.0f ); contactAt( 1.0f ); }
		else contactAt( tNear );
		return true;
	}

	if ( !testAxis(capAxis) ) return false;
	for ( auto i = 0; i < 3; ++i ) if ( !testAxis(axesA[i]) ) return false;
	for ( auto i = 0; i < 3; ++i ) if ( !testAxis(limen::vector::cross(axesA[i], capAxis)) ) return false;

	if ( limen::vector::dot(bestAxis, cB - box.center) < 0.0f ) bestAxis = -bestAxis;

	// where they meet: the capsule's deepest point toward the box (its segment's end nearest it, both when it lies along the face), halfway into the
	// overlap. Its middle less a radius was inside it, a capsule's height above the face (a portal's filter took it for what is in front)
	auto at = [&]( const pod::Vector3f& p ) { return p - bestAxis * ( radius - minOverlap * 0.5f ); };
	const float d1 = limen::vector::dot( p1, bestAxis ), d2 = limen::vector::dot( p2, bestAxis );
	if ( std::fabs( d1 - d2 ) < 0.01f ) {
		manifold.points.emplace_back( pod::Contact{ at( p1 ), bestAxis, minOverlap } );
		manifold.points.emplace_back( pod::Contact{ at( p2 ), bestAxis, minOverlap } );
	} else manifold.points.emplace_back( pod::Contact{ at( d1 < d2 ? p1 : p2 ), bestAxis, minOverlap } );
	return true;
}
bool impl::obbMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, MESH );
	REVERSE_COLLIDER( a, b, impl::meshObb );
}
bool impl::obbHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, CONVEX_HULL );
	REVERSE_COLLIDER( a, b, impl::hullObb );
}

void impl::drawObb( const pod::PhysicsBody& body ) {
	const auto& obb = body.collider.obb;
	auto transform = impl::getTransform(body);	
#if 1
	limen::debug::drawShape( obb, transform );
#else
	impl::getCorners( pod::aabbToObb( obb ), transform, corners );

	limen::debug::drawLine( corners[0], corners[1] ); limen::debug::drawLine( corners[1], corners[2] );
	limen::debug::drawLine( corners[2], corners[3] ); limen::debug::drawLine( corners[3], corners[0] );

	limen::debug::drawLine( corners[4], corners[5] ); limen::debug::drawLine( corners[5], corners[6] );
	limen::debug::drawLine( corners[6], corners[7] ); limen::debug::drawLine( corners[7], corners[4] );

	limen::debug::drawLine( corners[0], corners[4] ); limen::debug::drawLine( corners[1], corners[5] );
	limen::debug::drawLine( corners[2], corners[6] ); limen::debug::drawLine( corners[3], corners[7] );
#endif
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const pod::OBB& obb ) {
	body.collider.type = pod::ShapeType::OBB;
	body.collider.obb = obb;
	// a body turns about its position (entity's plus offset) where its mass is, inertia is a box about its own centre
	// a Source prop's origin is at its base, so the offset is the box centre
	if ( body.inverseMass != 0.0f && limen::vector::dot( obb.center, obb.center ) > 0.0f ) {
		body.offsetPosition += limen::quaternion::rotate( body.offsetOrientation, obb.center );
		body.collider.obb.center = {};
	}
	limen::physics::update( body );
	return body;
}