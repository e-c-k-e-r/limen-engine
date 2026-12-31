#include <limen/utils/math/physics/common.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/scene/scene.h>

// create ID from pointers
size_t impl::makePairKey( const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
	uintptr_t lhs = reinterpret_cast<uintptr_t>(&a);
	uintptr_t rhs = reinterpret_cast<uintptr_t>(&b);
	if ( lhs > rhs ) std::swap(lhs, rhs);
	size_t hash = limen::algo::fnv1a(lhs);
	return limen::algo::fnv1a(rhs, hash);
}

// marks a body as asleep
void impl::wakeBody( pod::PhysicsBody& body ) {
	if ( body.activity.frozen ) return; // it is thawed to be woken
	bool wasAwake = body.activity.awake;
	if ( !wasAwake ) {
		body.activity.sleepTimer = 0.0f;
		body.activity.settled = true; // (woken: it moves from here, whatever it is in)
	}

	body.activity.awake = true;

	if ( body.inverseMass == 0.0f && !body.activity.kinematic ) {
		// static bodies live in the static BVH, only dirty it for a body that moved or was asleep
		auto bounds = impl::computeAABB( body );
		bool moved = !wasAwake || bounds.min != body.bounds.min || bounds.max != body.bounds.max;
		body.bounds = bounds;
		if ( moved && body.world ) body.world->staticBvh.dirty = true;
	}
}
// marks body as awake
void impl::sleepBody( pod::PhysicsBody& body ) {
	bool wasAsleep = !body.activity.awake;

	body.activity.awake = false;
	body.velocity = pod::Vector3f{};
	body.angularVelocity = pod::Vector3f{};
}
// update body's grounded / sleep states
void impl::updateActivity( pod::PhysicsBody& body, float dt ) {
	// reset grounded state
	bool wasGrounded = body.activity.grounded;
	body.activity.grounded = false;
	body.activity.referenceFrame = NULL;
	body.activity.groundNormal = { 0, 1, 0 };

	// update bounds
	body.bounds = impl::computeAABB( body );

	// already asleep
	if ( !body.activity.awake ) return;

	// undo gravity
	pod::Vector3f gravity = limen::vector::isValid( body.gravity ) ? body.gravity : body.world->gravity;
	pod::Vector3f velocity = body.velocity - (gravity * dt);

	// check if body is moving using the test velocity
	float linSpeed2 = limen::vector::magnitude( velocity );
	float angSpeed2 = limen::vector::magnitude( body.angularVelocity );

	float angularEpsilon = pod::Activity::angularSleepEpsilon;
	{
		float radius = limen::vector::norm( ( body.bounds.max - body.bounds.min ) * 0.5f );
		if ( radius > EPS ) angularEpsilon = std::max( angularEpsilon, pod::Activity::linearSleepEpsilon / radius );
	}
	if ( body.activity.allowSleep && !body.drive.active &&
		linSpeed2 < pod::Activity::linearSleepEpsilon * pod::Activity::linearSleepEpsilon &&
		angSpeed2 < angularEpsilon * angularEpsilon ) {
		body.activity.sleepTimer += dt;
	} else {
		body.activity.sleepTimer = 0.0f;
	}
}

// returns an absolute transform while also allowing offsetting the collision body
// to-do: find a succinct way to explain this madness
pod::Transform<> impl::getTransform( const pod::PhysicsBody& body ) {
	pod::Transform<> t = {
		.position = body.offsetPosition,
		.orientation = body.offsetOrientation,
		.scale = {1, 1, 1},
		.reference = body.transform,
	};
	return limen::transform::flatten( t );
}
void impl::rotateAboutCenter( pod::PhysicsBody& body, const pod::Quaternion<>& dq ) {
	auto& transform = *body.transform;
	if ( body.offsetPosition.x == 0.0f && body.offsetPosition.y == 0.0f && body.offsetPosition.z == 0.0f ) { limen::transform::rotate( transform, dq ); return; }
	auto before = impl::getTransform( body ).position;
	limen::transform::rotate( transform, dq );
	transform.position += before - impl::getTransform( body ).position;
}
// get position of a body, uses bounds center or transform's position
pod::Vector3f impl::getPosition( const pod::PhysicsBody& body, bool useTransform ) {
	if ( !useTransform ) return impl::aabbCenter( body.bounds );
	if ( body.solving.valid ) return body.solving.position;
	return impl::getTransform( body ).position;
}
// applies a transform
pod::Vector3f impl::apply( const pod::Transform<>& t, const pod::Vector3f& p ) {
	return limen::transform::apply( t, p );
//	return limen::quaternion::rotate( t.orientation, p * t.scale ) + t.position; // explicitly needed to copy or GCC breaks
}
// applies an inverse transform
pod::Vector3f impl::applyInverse( const pod::Transform<>& t, const pod::Vector3f& p ) {
	return limen::transform::applyInverse( t, p );
}
/*
// these isometrically applies a transform
pod::Vector3f impl::apply( const pod::Transform<>& t, const pod::Vector3f& p ) {
	return limen::quaternion::rotate( t.orientation, p + t.position );
}
pod::Vector3f impl::applyInverse( const pod::Transform<>& t, const pod::Vector3f& p ) {
	return limen::quaternion::rotate( limen::quaternion::inverse( t.orientation ), p - t.position );
}
*/

limen::stl::string impl::similarMass( const pod::PhysicsBody& body ) {
	static limen::stl::vector<std::pair<float, limen::stl::string>> masses = {
		{ 5e-6,		"snowflake" },
		{ 2.5e-3,	"ping-pong ball" },
		{ 5e-3,		"penny" },
		{ 0.05,		"golf ball" },
		{ 0.17,		"billard ball" },
		{ 2,		"bag of sugar" },
		{ 7,		"male cat" },
		{ 10,		"bowling ball" },
		{ 30,		"dog" },
		{ 60,		"cheetah" },
		{ 90,		"adult male human" },
		{ 250,		"refrigerator" },
		{ 600,		"race horse" },
		{ 1000,		"small car" },
		{ 1650,		"medium car" },
		{ 2500,		"large car" },
		{ 6000,		"t-rex" },
		{ 7200,		"elephant" },
		{ 8e4,		"space shuttle" },
		{ 7e5,		"locomotive" },
		{ 9.2e6,	"Eiffel tower" },
		{ 6e24,		"the Earth" },
		{ 7e24,		"really freaking heavy" },
	};


	limen::stl::string value = "?";
	if ( body.inverseMass == 0.0f ) return value;
	float mass = 1.0f / body.inverseMass;
	for ( auto& [ m, s ] : masses ) if ( mass < m ) return s;
	return value;
}

// creates a view of a hull body
pod::PhysicsBody impl::physicsBodyHullView( const pod::PhysicsBody& body, int32_t index ) {
	pod::PhysicsBody view = body;
	view.viewIndex = index;
	return view;
}
// creates a view of a triangle
pod::PhysicsBody impl::physicsBodyTriView( const pod::TriangleWithNormal triangle, const pod::PhysicsBody& body ) {
	pod::PhysicsBody view = body;
	view.collider.type = pod::ShapeType::TRIANGLE;
	view.collider.triangle = triangle;
	// calculate normal if needed
	if ( limen::vector::magnitude( view.collider.triangle.normal ) < 0.001f ) {
		view.collider.triangle.normal = impl::triangleNormal( (const pod::Triangle&) triangle );
	}
	// assume triangle is already transformed
	view.offsetPosition = {};
	view.offsetOrientation = {0,0,0,1};
	view.transform = NULL;
	return view;
}
// creates a view of a mesh's triangle by triID
pod::PhysicsBody impl::physicsBodyTriView( const pod::PhysicsBody& body, size_t triID ) {
	auto tri = impl::fetchTriangle( *body.collider.mesh.mesh, triID, body );
	return impl::physicsBodyTriView( tri, body );
}
// checks whether or not two bodies would collide by mask
bool impl::shouldCollide( const pod::Collider& a, const pod::Collider& b ) {
	if ( !( ( a.category & b.mask ) && ( b.category & a.mask ) ) ) return false;
	if ( a.group != 0 && a.group == b.group ) return !( ( a.groupIgnores >> b.groupIndex ) & 1 ) && !( ( b.groupIgnores >> a.groupIndex ) & 1 );
	return true;
}
bool impl::spares( const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
	return ( a.spared && b.object && a.spared == b.object->uid() ) || ( b.spared && a.object && b.spared == a.object->uid() );
}
bool impl::shouldCollide( const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return false; // this shouldn't ever happen if we're segregating static bodies from dynamic bodies in the broadphase
	// (one that spares the other's entity: a projectile and what launched it)
	if ( impl::spares( a, b ) ) return false;
	return impl::shouldCollide( a.collider, b.collider );
}

// returns an inverse inertia matrix from an inertia tensor
pod::Matrix3f impl::computeWorldInverseInertia( const pod::PhysicsBody& b ) {
	if ( b.inverseMass == 0.0f ) return pod::Matrix3f{};
	if ( b.solving.valid ) return b.solving.inverseInertia;

	auto t = impl::getTransform( b );
	// a locked axis (angularFactor 0) has no angular response, the solver used to take its share off the linear effect
	pod::Matrix3f invI_local = limen::matrix::diagonal( b.inverseInertiaTensor * b.angularFactor );
	pod::Matrix3f R = limen::quaternion::matrix3( t.orientation );

#if 1
	return R * invI_local * limen::matrix::transpose(R);
#else
	return limen::matrix::transpose(R) * invI_local * R;
#endif
}

// normalizes the delta between two bodies / contacts by the distance (as it was already computed) if non-zero
// a lot of collider v colliders use this semantic
pod::Vector3f impl::normalizeDelta( const pod::Vector3f& delta, float dist, const pod::Vector3f& fallback ) {
	return ( dist > EPS ) ? delta / dist : fallback;
}

float impl::combineMaterial( pod::CombineMode a, pod::CombineMode b, float valueA, float valueB ) {
	switch ( std::max( a, b ) ) {
		case pod::CombineMode::MIN: return std::min( valueA, valueB );
		case pod::CombineMode::MULTIPLY: return valueA * valueB;
		case pod::CombineMode::MAX: return std::max( valueA, valueB );
		default: return ( valueA + valueB ) * 0.5f;
	}
}

// computes the tangent of a normal
pod::Vector3f impl::computeTangent( const pod::Vector3f& normal ) {
	pod::Vector3f up = ( std::fabs(normal.y) < 0.999f ) ? pod::Vector3f{0,1,0} : pod::Vector3f{1,0,0}; // pick a vector not parallel to normal
	pod::Vector3f tangent = limen::vector::normalize( limen::vector::cross( up, normal ) );
	return tangent;
}
// returns the closest point on an A->B segment
pod::Vector3f impl::closestPointOnSegment( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b ) {
	pod::Vector3f ab = b - a;
	float abSq = limen::vector::dot(ab, ab);
	if ( abSq < EPS ) return a; // degenerate segment
	float t = std::clamp( limen::vector::dot(p - a, ab) / abSq, 0.0f, 1.0f );
	return a + ab * t;
}
// 
std::pair<pod::Vector3f, pod::Vector3f> impl::closestSegmentSegment( const pod::Vector3f& A, const pod::Vector3f& B, const pod::Vector3f& C, const pod::Vector3f& D ) {
	auto u = B - A;
	auto v = D - C;
	auto w = A - C;

	float a = limen::vector::dot( u, u );
	float b = limen::vector::dot( u, v );
	float c = limen::vector::dot( v, v );
	float d = limen::vector::dot( u, w );
	float e = limen::vector::dot( v, w );
	
	float Dd = a*c - b*b;

	float sc, sN, sD = Dd;
	float tc, tN, tD = Dd;

	if ( Dd < EPS ) {
		sN = 0.0f;
		sD = 1.0f;
		tN = e;
		tD = c;
	} else {
		sN = (b*e - c*d);
		tN = (a*e - b*d);
		if (sN < 0) { sN = 0; tN = e; tD = c; }
		else if (sN > sD) { sN = sD; tN = e + b; tD = c; }
	}

	if ( tN < 0 ) {
		tN = 0;
		if (-d < 0) sN = 0;
		else if (-d > a) sN = sD;
		else { sN = -d; sD = a; }
	} else if ( tN > tD ) {
		tN = tD;
		if ((-d + b) < 0) sN = 0;
		else if ((-d + b) > a) sN = sD;
		else { sN = (-d + b); sD = a; }
	}

	sc = ( fabs(sN) < EPS ) ? 0 : ( sN / sD );
	tc = ( fabs(tN) < EPS ) ? 0 : ( tN / tD );

	return { A + u * sc, C + v * tc };
}
// returns the closest point on an AABB to a segment (alternating projections)
pod::Vector3f impl::closestPointSegmentAabb( const pod::Vector3f& p1, const pod::Vector3f& p2, const pod::AABB& box ) {
	// direction of line segment
	auto d = p2 - p1;
	float len2 = limen::vector::magnitude( d );

	// degenerate segment
	if ( len2 < EPS2 ) return limen::vector::clamp( p1, box.min, box.max );

	// iterate: project the box point onto the segment, then clamp back into the box
	pod::Vector3f q = limen::vector::clamp( p1, box.min, box.max );
	for ( auto i = 0; i < 8; ++i ) {
		float t = std::clamp( limen::vector::dot( q - p1, d ) / len2, 0.0f, 1.0f );
		auto p = p1 + d * t;
		auto newQ = limen::vector::clamp( p, box.min, box.max );
		if ( limen::vector::distanceSquared( newQ, q ) < EPS2 ) { q = newQ; break; }
		q = newQ;
	}

	return q;
}
// returns the barycentric coordinates of a point on a triangle
pod::Vector3f impl::computeBarycentric( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c, bool clamps ) {
	// edges
	auto ab = b - a;
	auto ac = c - a;
	auto ao = p - a;

	// compute barycentric coords wrt triangle
	float d1 = limen::vector::dot(ab, ao);
	float d2 = limen::vector::dot(ac, ao);
	float d00 = limen::vector::dot(ab, ab);
	float d01 = limen::vector::dot(ab, ac);
	float d11 = limen::vector::dot(ac, ac);

	float denom = d00 * d11 - d01 * d01;

	float v = (d11*d1 - d01*d2) / denom;
	float w = (d00*d2 - d01*d1) / denom;
	float u = 1.0f - v - w;

	// clamp to triangle
	if ( clamps && (u < 0 || v < 0 || w < 0) ) {
		// if projected point is outside, snap to edges or vertices
		// check against AB
		float t = std::clamp(limen::vector::dot( ao, ab ) / d00, 0.0f, 1.0f);
		auto pAB = a + (ab * t);
		float distAB = limen::vector::dot( p - pAB, p - pAB );
		//float distAB = limen::vector::dot( pAB, pAB );

		// check against AC
		float t2 = std::clamp(limen::vector::dot( ao, ac ) / d11, 0.0f, 1.0f);
		auto pAC = a + (ac * t2);
		float distAC = limen::vector::dot( p - pAC, p - pAC );
		//float distAC = limen::vector::dot( pAC, pAC );

		// check against BC
		auto bc = c - b;
		float d22 = limen::vector::dot( bc, bc );
		float t3 = std::clamp(limen::vector::dot( p - b, bc ) / d22, 0.0f, 1.0f); 
		//float t3 = std::clamp(limen::vector::dot( -b, bc ) / d22, 0.0f, 1.0f);

		auto pBC = b + ( bc * t3 );
		float distBC = limen::vector::dot( p - pBC, p - pBC );
		//float distBC = limen::vector::dot( pBC, pBC );

		// pick closest edge/vertex
		if ( distAB <= distAC && distAB <= distBC ) return { 1.0f - t, t, 0.0f };
		if ( distAC <= distBC ) return { 1.0f - t2, 0.0f, t2 };
		return { 0.0f, 1.0f - t3, t3 };
	}
	
	return { u, v, w };
}
// made a huge mess of probably mixing up arguments................
pod::Vector3f impl::computeBarycentric(const pod::Vector3f& p, const pod::Triangle& tri, bool clamps ) {
	return impl::computeBarycentric( p, tri.points[0], tri.points[1], tri.points[2], clamps );
}
pod::Vector3f impl::interpolateWithBarycentric( const pod::Vector3f& bary, const pod::Vector3f a, const pod::Vector3f b, const pod::Vector3f c ) {
	return a * bary.x + b * bary.y + c * bary.z;
}
pod::Vector3f impl::interpolateWithBarycentric( const pod::Vector3f& bary, const pod::Vector3f points[3] ) {
	return impl::interpolateWithBarycentric( bary, points[0], points[1], points[2] );
}
// returns if a point is inside a triangle
bool impl::pointInTriangle( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c ) {
	auto bary = impl::computeBarycentric( p, a, b, c, false );
	return ( bary.x >= -EPS && bary.y >= -EPS && bary.z >= -EPS );
}
bool impl::pointInTriangle( const pod::Vector3f& p, const pod::Triangle& tri ) {
	auto bary = impl::computeBarycentric( p, tri, false );
	return ( bary.x >= -EPS && bary.y >= -EPS && bary.z >= -EPS );
}
// returns the closest point on a triangle (possible duplicate of computeBarycentric)
pod::Vector3f impl::closestPointOnTriangle( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c ) {
	// check if P in vertex region outside A
	pod::Vector3f ab = b - a;
	pod::Vector3f ac = c - a;
	pod::Vector3f ap = p - a;
	float d1 = limen::vector::dot(ab, ap);
	float d2 = limen::vector::dot(ac, ap);
	if (d1 <= 0 && d2 <= 0) return a;

	// check if P in vertex region outside B
	pod::Vector3f bp = p - b;
	float d3 = limen::vector::dot(ab, bp);
	float d4 = limen::vector::dot(ac, bp);
	if (d3 >= 0 && d4 <= d3) return b;

	// check if P in edge region of AB, if so return projection on AB
	float vc = d1 * d4 - d3 * d2;
	if (vc <= 0 && d1 >= 0 && d3 <= 0) {
		float v = d1 / (d1 - d3);
		return a + ab * v;
	}

	// check vertex region outside C
	pod::Vector3f cp = p - c;
	float d5 = limen::vector::dot(ab, cp);
	float d6 = limen::vector::dot(ac, cp);
	if (d6 >= 0 && d5 <= d6) return c;

	// check edge region of AC
	float vb = d5 * d2 - d1 * d6;
	if (vb <= 0 && d2 >= 0 && d6 <= 0) {
		float w = d2 / (d2 - d6);
		return a + ac * w;
	}

	// check edge region of BC
	float va = d3 * d6 - d5 * d4;
	if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
		float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		return b + (c - b) * w;
	}

	// p inside face region. Return projection onto face
	float denom = 1.0f / (va + vb + vc);
	float v = vb * denom;
	float w = vc * denom;
	return a + ab * v + ac * w;
}
pod::Vector3f impl::closestPointOnTriangle( const pod::Vector3f& p, const pod::Triangle& tri ) {
	return impl::closestPointOnTriangle( p, tri.points[0], tri.points[1], tri.points[2] );
}
// reorients a normal from body A to body B
pod::Vector3f impl::orientNormalToAB( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Vector3f n ) {
	return limen::vector::normalize( limen::vector::dot( n, impl::getPosition( b ) - impl::getPosition( a ) ) < 0.0f ? -n : n );
}
//
float impl::segmentTriangleDistanceSq( const pod::Vector3f& p0, const pod::Vector3f& p1, const pod::Triangle& tri, pod::Vector3f& outSeg, pod::Vector3f& outTri ) {
	float best = std::numeric_limits<float>::max();

	auto n = limen::vector::cross( tri.points[1]-tri.points[0], tri.points[2]-tri.points[0] );
	float denom = limen::vector::dot( n, n );
	if ( denom > EPS ) {
		n /= std::sqrt( denom );
		float d0 = limen::vector::dot( p0 - tri.points[0], n );
		float d1 = limen::vector::dot( p1 - tri.points[0], n );

		if ( (d0 * d1) <= 0.0f ) {
			float denom = d0 - d1;

			if ( std::abs(denom) > EPS ) {
				float t = d0 / denom;
				auto q = p0 + (p1 - p0) * t;
				if ( impl::pointInTriangle( q, tri ) ) {
					outSeg = q;
					outTri = q;
					return 0.0f;
				}
			}
		}
	}

	// segment endpoints to triangle
	for ( auto p : { p0, p1 } ) {
		auto q = impl::closestPointOnTriangle( p, tri );
		float d = limen::vector::distanceSquared( p, q );
		if ( d < best ) {
			best = d;
			outSeg = p;
			outTri = q;
		}
	}

	// segment edges to tri edges
	for ( auto i = 0; i < 3; i++ ) {
		auto j = ( i + 1 ) % 3;
		auto [s,e] = impl::closestSegmentSegment( p0, p1, tri.points[i], tri.points[j] );
		float d = limen::vector::distanceSquared( s, e );
		if ( d < best ) {
			best = d;
			outSeg = s;
			outTri = e;
		}
	}

	return best;
}

// Separating Axis Theorem test
bool impl::testSeparatingAxis( const pod::Triangle& triangle, const pod::OBB& box, const pod::Vector3f& axis, const pod::Vector3f axes[3], float& outMinOverlap, pod::Vector3f& outBestAxis ) {
	float mag2 = limen::vector::magnitude( axis );
	if ( mag2 < EPS2 ) return true;
	pod::Vector3f n = axis / std::sqrt( mag2 );

	// project triangle
	float p0 = limen::vector::dot( triangle.points[0], n );
	float p1 = limen::vector::dot( triangle.points[1], n );
	float p2 = limen::vector::dot( triangle.points[2], n );
	float minT = std::min( { p0, p1, p2 } );
	float maxT = std::max( { p0, p1, p2 } );

	// project box
	float pB = limen::vector::dot( box.center, n );
	float rB = impl::projectExtents( box, n, axes );

	float minB = pB - rB;
	float maxB = pB + rB;

	// check for separation
	if ( minT > maxB || maxT < minB ) return false;

	// calculate overlap depth
	float overlap = std::min(maxT, maxB) - std::max(minT, minB);
	if ( overlap < outMinOverlap ) {
		outMinOverlap = overlap;
		outBestAxis = n;
	}
	return true;
}
bool impl::testSeparatingAxis( const pod::OBB& boxA, const pod::OBB& boxB, const pod::Vector3f axesA[3], const pod::Vector3f axesB[3], const pod::Vector3f& axis, float& outMinOverlap, pod::Vector3f& outBestAxis ) {
	float mag2 = limen::vector::magnitude(axis);
	if ( mag2 < EPS2 ) return true;
	pod::Vector3f n = axis / std::sqrt( mag2 );

	float pA = limen::vector::dot( boxA.center, n );
	float rA = impl::projectExtents( boxA, n, axesA );

	float pB = limen::vector::dot( boxB.center, n );
	float rB = impl::projectExtents( boxB, n, axesB );

	float dist = std::fabs( pB - pA );
	float overlap = ( rA + rB ) - dist;

	if ( overlap < 0.0f ) return false;

	if ( overlap < outMinOverlap ) {
		outMinOverlap = overlap;
		outBestAxis = n;
	}
	return true;
}

// Sutherland-Hodgman polygon clipping
void impl::clipPolygon( pod::Vector3f* poly, int& polyCount, const pod::Plane& plane ) {
	if ( polyCount == 0 ) return;

	int outCount = 0;
	pod::Vector3f out[32];

	for ( auto i = 0; i < polyCount; i++ ) {
		auto curr = poly[i];
		auto prev = poly[(i + polyCount - 1) % polyCount];

		float dCurr = limen::vector::dot(plane.normal, curr) - plane.offset;
		float dPrev = limen::vector::dot(plane.normal, prev) - plane.offset;

		if ( dCurr <= 0.0f ) {
			if ( dPrev > 0.0f ) {
				float t = dPrev / (dPrev - dCurr);
				out[outCount++] = prev + (curr - prev) * t;
			}
			out[outCount++] = curr;
		}
		else if ( dPrev <= 0.0f ) {
			float t = dPrev / (dPrev - dCurr);
			out[outCount++] = prev + (curr - prev) * t;
		}
	}

	polyCount = outCount;
	for ( auto i = 0; i < outCount; i++ ) poly[i] = out[i];
}
void impl::clipPolygon( pod::Vector3f* poly, int& polyCount, const pod::AABB& aabb ) {
	pod::Plane planes[6] = {
		{ pod::Vector3f{-1, 0, 0}, -aabb.max.x },
		{ pod::Vector3f{ 1, 0, 0},  aabb.min.x },
		{ pod::Vector3f{ 0,-1, 0}, -aabb.max.y },
		{ pod::Vector3f{ 0, 1, 0},  aabb.min.y },
		{ pod::Vector3f{ 0, 0,-1}, -aabb.max.z },
		{ pod::Vector3f{ 0, 0, 1},  aabb.min.z }
	};

	for ( auto i = 0; i < 6; i++ ) {
		impl::clipPolygon( poly, polyCount, planes[i] );
		// degenerated
		if ( polyCount < 3 ) {
			polyCount = 0;
			break;
		}
	}
}
// returns the center of a triangle
pod::Vector3f impl::triangleCenter( const pod::Triangle& tri ) {
	return ( tri.points[0] + tri.points[1] + tri.points[2] ) / 3.0f;
}
// returns the normal of a triangle
pod::Vector3f impl::triangleNormal( const pod::Triangle& tri ) {
	return limen::vector::normalize(limen::vector::cross(tri.points[1] - tri.points[0], tri.points[2] - tri.points[0]));
}
pod::Vector3f impl::triangleNormal( const pod::TriangleWithNormal& tri ) {
	if ( limen::vector::magnitude( tri.normal ) < 0.001f )  return impl::triangleNormal( (const pod::Triangle&) tri );
	return tri.normal;
}
// if body is a mesh, apply its transform to the triangles, else reorient the normal with respect to the body
pod::TriangleWithNormal impl::fetchTriangle( const limen::Mesh& mesh, size_t packedID, const pod::PhysicsBody& body ) {
	auto [ viewID, triID ] = pod::BVH::unpackID(packedID);
	auto tri = limen::mesh::fetchTriangle( mesh, viewID, triID );

	auto transform = impl::getTransform( body );

	if ( body.collider.type == pod::ShapeType::MESH || body.collider.type == pod::ShapeType::CONVEX_HULL ) {
		FOR_EACH(3, {
			tri.points[i] = impl::apply( transform, tri.points[i] );
		});
		tri.normal = limen::quaternion::rotate( transform.orientation, impl::scaledNormal( tri.normal, transform.scale ) );
	}
	#if REORIENT_NORMALS_ON_FETCH
	else {
		auto triCenter = impl::triangleCenter( tri );
		auto delta = impl::getPosition( body ) - triCenter;
		if ( limen::vector::dot(tri.normal, delta) < 0.0f ) tri.normal = -tri.normal;
	}
	#endif

	return tri;
}

// returns whether or not two AABBs are overlapping (with SIMD speedup)
bool impl::aabbOverlap( const pod::AABB& a, const pod::AABB& b ) {
#if LIMEN_USE_SIMD
	return limen::simd::all( limen::simd::lessEquals( a.min, b.max ) ) && limen::simd::all( limen::simd::greaterEquals( a.max, b.min ) );
#else
	return ( a.min - EPS ) <= ( b.max + EPS ) && ( a.max + EPS ) >= ( b.min - EPS );
#endif
}
// returns the surface area an AABB covers
float impl::aabbSurfaceArea(const pod::AABB& aabb) {
	auto d = limen::vector::max( ( aabb.max - aabb.min ), pod::Vector3f{} );
	return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
}
// returns the bounds a line segment covers with a radius (for capsules)
pod::AABB impl::computeSegmentAABB( const pod::Vector3f& p1, const pod::Vector3f p2, float r ) {
	return { 
		limen::vector::min( p1, p2 ) - r,
		limen::vector::max( p1, p2 ) + r,
	};
}
// returns the closest point on an AABB
pod::Vector3f impl::closestPointOnAABB(const pod::Vector3f& p, const pod::AABB& box) {
	return limen::vector::clamp( p, box.min, box.max );
}
// returns the AABB of a triangle
pod::AABB impl::computeTriangleAABB( const pod::Triangle& tri ) {
	return {
		limen::vector::min( limen::vector::min( tri.points[0], tri.points[1] ), tri.points[2] ),
		limen::vector::max( limen::vector::max( tri.points[0], tri.points[1] ), tri.points[2] ),
	};
}
// returns the AABB of a hull
pod::AABB impl::computeConvexHullAABB( const limen::Mesh::View& view, const limen::Mesh::AttributeView& positions, pod::AABB bounds ) {
	for ( size_t i = 0; i < view.vertex.count; ++i ) {
		pod::Vector3f v = limen::mesh::fetchVertex( view, positions, i );
		bounds.min = limen::vector::min( bounds.min, v );
		bounds.max = limen::vector::max( bounds.max, v );
	}

	return bounds;
}
pod::AABB impl::computeConvexHullAABB( const limen::Mesh::View& view, pod::AABB bounds ) {
	return impl::computeConvexHullAABB( view, view["position"], bounds );
}
// combines two AABBs
pod::AABB impl::mergeAabb( const pod::AABB& a, const pod::AABB& b ) {
	return {
		limen::vector::min( a.min, b.min ),
		limen::vector::max( a.max, b.max ),
	};
}
// returns the center of an AABB
pod::Vector3f impl::aabbCenter( const pod::AABB& aabb ) {
	return ( aabb.max + aabb.min ) * 0.5f;
}
// returns the half extents of an AABB
pod::Vector3f impl::aabbExtent( const pod::AABB& aabb ) {
	return limen::vector::abs( aabb.max - aabb.min ) * 0.5f;
}
// returns the min bound of an OBB
pod::Vector3f impl::obbMin( const pod::OBB& obb ) {
	return obb.center - obb.extent;
}
// returns the max bound of an OBB
pod::Vector3f impl::obbMax( const pod::OBB& obb ) {
	return obb.center + obb.extent;
}
// converts a min-max AABB to center-extents OBB
pod::OBB impl::aabbToObb( const pod::AABB& aabb ) {
#if OBB_EXTENT_CENTER
	return pod::OBB{
		.extent = impl::aabbExtent( aabb ),
		.center = impl::aabbCenter( aabb ),
	};
#else
	return pod::OBB{
		.center = impl::aabbCenter( aabb ),
		.extent = impl::aabbExtent( aabb ),
	};
#endif
}
// converts a center-extents OBB to min-max AABB
pod::AABB impl::obbToAabb( const pod::OBB& obb ) {
	return pod::AABB{
		.min = impl::obbMin( obb ),
		.max = impl::obbMax( obb ),
	};
}
// returns AABB axes
void impl::boxAxes( pod::Vector3f axes[3] ) {
	axes[0] = {1,0,0};
	axes[1] = {0,1,0};
	axes[2] = {0,0,1};
}
// returns OBB axes
void impl::boxAxes( pod::Vector3f axes[3], const pod::Transform<>& transform ) {
	axes[0] = limen::quaternion::rotate(transform.orientation, pod::Vector3f{1,0,0});
	axes[1] = limen::quaternion::rotate(transform.orientation, pod::Vector3f{0,1,0});
	axes[2] = limen::quaternion::rotate(transform.orientation, pod::Vector3f{0,0,1});
}
// computes a box's extents from given axes
pod::Vector3f impl::extentFromAxes( const pod::OBB& box, const pod::Vector3f axes[3] ) {
	return ( limen::vector::abs(axes[0]) * box.extent.x ) + ( limen::vector::abs(axes[1]) * box.extent.y ) + ( limen::vector::abs(axes[2]) * box.extent.z );
}
//
float impl::projectExtents( const pod::OBB& box, const pod::Vector3f& normal, const pod::Vector3f axes[3] ) {
	return limen::vector::dot(box.extent, limen::vector::abs( pod::Vector3f{
		limen::vector::dot(axes[0], normal),
		limen::vector::dot(axes[1], normal),
		limen::vector::dot(axes[2], normal)
	} ) );
//	return box.extent.x * std::fabs(limen::vector::dot(axes[0], normal)) + box.extent.y * std::fabs(limen::vector::dot(axes[1], normal)) + box.extent.z * std::fabs(limen::vector::dot(axes[2], normal));
}
// transforms an AABB into world-space
pod::AABB impl::transformAabbToWorld( const pod::AABB& aabb, const pod::Transform<>& transform ) {
	auto box = impl::worldObb( impl::aabbToObb( aabb ), transform );
	pod::Vector3f axes[3];
	impl::boxAxes( axes, transform );

	pod::Vector3f extent = impl::extentFromAxes( box, axes );

	return { box.center - extent, box.center + extent };
}
// its corners scaled, min and max kept apart under a negative scale
pod::AABB impl::scaleAabb( const pod::AABB& box, const pod::Vector3f& scale ) {
	const auto a = box.min * scale, b = box.max * scale;
	return { limen::vector::min( a, b ), limen::vector::max( a, b ) };
}
// conservative: a non-uniform scale makes an ellipsoid of a ball, this is the ball around it
float impl::scaledRadius( float radius, const pod::Vector3f& scale ) {
	return radius * limen::vector::max( limen::vector::abs( scale ) );
}
float impl::radiusOf( const pod::PhysicsBody& body ) {
	return impl::scaledRadius( body.collider.type == pod::ShapeType::CAPSULE ? body.collider.capsule.radius : body.collider.sphere.radius, impl::getTransform( body ).scale );
}
// a normal goes through the inverse scale to stay square to its scaled face; a uniform scale only flips it
pod::Vector3f impl::scaledNormal( const pod::Vector3f& normal, const pod::Vector3f& scale ) {
	if ( scale.x == scale.y && scale.y == scale.z ) return scale.x < 0.0f ? -normal : normal;
	return limen::vector::normalize( normal / scale );
}
pod::OBB impl::scaledObb( const pod::OBB& box, const pod::Vector3f& scale ) {
	pod::OBB scaled = box;
	scaled.center = box.center * scale;
	scaled.extent = box.extent * limen::vector::abs( scale );
	return scaled;
}
pod::OBB impl::worldObb( const pod::OBB& box, const pod::Transform<>& transform ) {
	auto placed = impl::scaledObb( box, transform.scale );
	placed.center = impl::apply( transform, box.center );
	return placed;
}
// returns the line segment of a capsule
std::pair<pod::Vector3f, pod::Vector3f> impl::getCapsuleSegment( const pod::PhysicsBody& body ) {
	const auto transform = impl::getTransform( body );
	const auto& capsule = body.collider.capsule;
	const pod::Vector3f up = limen::quaternion::rotate( transform.orientation, capsule.up * transform.scale );

	// segment defines the cylinder axis only (ignore spherical ends)
	auto p1 = transform.position + up;
	auto p2 = transform.position - up;
	return { p1, p2 };
}
// computes the AABB for a given body
pod::AABB impl::computeAABB( const pod::PhysicsBody& body ) {
	const auto transform = impl::getTransform( body );
	switch ( body.collider.type ) {
		case pod::ShapeType::AABB: {
			return impl::transformAabbToWorld( body.collider.aabb, transform );
		} break;
		case pod::ShapeType::OBB: {
			return impl::transformAabbToWorld( impl::obbToAabb( body.collider.obb ), transform );
		} break;
		case pod::ShapeType::SPHERE: {
			const float radius = impl::scaledRadius( body.collider.sphere.radius, transform.scale );
			return {
				transform.position - radius,
				transform.position + radius,
			};
		} break;
		case pod::ShapeType::CAPSULE: {
			auto [ p1, p2 ] = impl::getCapsuleSegment( body );
			return impl::computeSegmentAABB( p1, p2, impl::scaledRadius( body.collider.capsule.radius, transform.scale ) );
		} break;
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL: {
			if ( body.collider.mesh.bvh ) return impl::transformAabbToWorld( body.collider.mesh.bvh->rootBounds, transform );
			const auto& meshData = *body.collider.mesh.mesh;
			pod::AABB bounds = { {  FLT_MAX,  FLT_MAX,  FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } };
			for ( const auto& view : meshData.buffer_views ) bounds = impl::computeConvexHullAABB( view, view["position"], bounds );
			return impl::transformAabbToWorld( bounds, transform );
		}
		case pod::ShapeType::PLANE: {
			// planes are infinite, use a large finite proxy box for broadphase
			// to-do: replace with a proper infinite-plane broadphase test
			// a plane takes the half-space behind it, as big as the cube whatever way it faces; the old signed tangent sum was zero thick or inverted for sloped planes and walls
			const float extent = 1.0e4f;
			return { { -extent, -extent, -extent }, { extent, extent, extent } };
		} break;
		case pod::ShapeType::TRIANGLE: {
			// triangles are stored in world-space (transform is ignored in narrowphase)
			return impl::computeTriangleAABB( body.collider.triangle );
		} break;
		default: {
		} break;
	}

	return {};
}
// gets the corners of an AABB
void impl::getCorners( const pod::AABB& aabb, pod::Vector3f corners[8] ) {
	corners[0] = {aabb.min.x, aabb.min.y, aabb.min.z};
	corners[1] = {aabb.max.x, aabb.min.y, aabb.min.z};
	corners[2] = {aabb.max.x, aabb.max.y, aabb.min.z};
	corners[3] = {aabb.min.x, aabb.max.y, aabb.min.z};
	corners[4] = {aabb.min.x, aabb.min.y, aabb.max.z};
	corners[5] = {aabb.max.x, aabb.min.y, aabb.max.z};
	corners[6] = {aabb.max.x, aabb.max.y, aabb.max.z};
	corners[7] = {aabb.min.x, aabb.max.y, aabb.max.z};
}
void impl::getCorners( const pod::AABB& aabb, const pod::Transform<>& transform, pod::Vector3f corners[8] ) {
	impl::getCorners( aabb, corners );
	FOR_EACH( 8, {
		corners[i] = impl::apply( transform, corners[i] );
	});
}
// transforms an AABB into local space
pod::AABB impl::transformAabbToLocal( const pod::AABB& box, const pod::Transform<>& transform ) {
	pod::Vector3f corners[8] = {
		{ box.min.x, box.min.y, box.min.z },
		{ box.max.x, box.min.y, box.min.z },
		{ box.min.x, box.max.y, box.min.z },
		{ box.max.x, box.max.y, box.min.z },
		{ box.min.x, box.min.y, box.max.z },
		{ box.max.x, box.min.y, box.max.z },
		{ box.min.x, box.max.y, box.max.z },
		{ box.max.x, box.max.y, box.max.z },
	};

	pod::AABB out = {
		{  FLT_MAX,  FLT_MAX,  FLT_MAX },
		{ -FLT_MAX, -FLT_MAX, -FLT_MAX },
	};

	FOR_EACH(8, {
		auto local = impl::applyInverse( transform, corners[i] );
		out.min = limen::vector::min( out.min, local );
		out.max = limen::vector::max( out.max, local );
	});
	return out;
}

float impl::getMaterialTransmittance( const limen::stl::string& materialName ) {
	if ( limen::string::contains(materialName, "chainlink") ||
		 limen::string::contains(materialName, "metalgrate") ) return 0.9f;

	// woods
	if ( limen::string::contains(materialName, "wood") ) return 0.4f;

	// hollow metal
	if ( limen::string::contains(materialName, "duct") ) return 0.7f;

	// solid dense materials
	if ( limen::string::contains(materialName, "concrete") ||
		 limen::string::contains(materialName, "metal") ||
		 limen::string::contains(materialName, "dirt") ) return 0.15f;

	return 0.2f;
}
limen::stl::string impl::getMaterialName( const pod::PhysicsBody& body, uint32_t packedID ) {
	if ( packedID == (uint32_t)(-1) ) return "";
	if ( body.collider.type != pod::ShapeType::MESH ) return "";
	if ( !body.collider.mesh.mesh ) return "";
	const auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	const int32_t material = limen::graph::materialOf( resources, *body.collider.mesh.mesh, packedID );
	return 0 <= material && material < (int32_t) resources.materials.keys.size() ? resources.materials.keys[material] : "";
}
//
// quantized AABBs
bool impl::aabbOverlap( const pod::qAABB& a, const pod::qAABB& b ) {
	return (a.min <= b.max) && (a.max >= b.min);
}
pod::qAABB impl::mergeAabb( const pod::qAABB& a, const pod::qAABB& b ) {
	return {
		limen::vector::min( a.min, b.min ),
		limen::vector::max( a.max, b.max ),
	};
}
pod::qAABB impl::quantizeAABB( const pod::AABB& box, const pod::AABB& root, const pod::Vector3f& invScale ) {
	pod::Vector3f min = (box.min - root.min) * invScale;
	pod::Vector3f max = (box.max - root.min) * invScale;

	// floor min / ceil max so the quantized box stays conservative (truncating max would shrink it)
	min = limen::vector::floor( limen::vector::clamp( min, 0.0f, 65535.0f ) );
	max = limen::vector::ceil( limen::vector::clamp( max, 0.0f, 65535.0f ) );

	return { min, max };
}
pod::AABB impl::dequantizeAABB( const pod::qAABB& qbox, const pod::AABB& root ) {
	pod::Vector3f scale = (root.max - root.min) / 65535.0f;
	return impl::dequantizeAABB( qbox, root, scale );
}
pod::AABB impl::dequantizeAABB( const pod::qAABB& qbox, const pod::AABB& root, const pod::Vector3f& scale ) {
	return {
		root.min + static_cast<pod::Vector3f>(qbox.min) * scale,
		root.min + static_cast<pod::Vector3f>(qbox.max) * scale
	};
}
pod::Vector3f impl::computeDequantizeScale( const pod::AABB& root ) {
	return (root.max - root.min) * (1.0f / 65535.0f);
}

pod::Vector3f impl::computeQuantizeScale( const pod::AABB& root ) {
	pod::Vector3f extent = root.max - root.min;
	extent = limen::vector::max( extent, pod::Vector3f{EPS, EPS, EPS} );
	return limen::vector::divide( 65535.0f, extent );
}