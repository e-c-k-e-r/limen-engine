#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/engine/entity/entity.h>

// a shape swept through the world: conservative advancement over the GJK distance of the shapes' cores (a moved convex pair's distance is convex in
// how far it has moved, so each step of gap / closing speed lands at or short of where they meet, never past it)

pod::Vector3f impl::Core::support( const pod::Vector3f& dir ) const {
	if ( body ) return impl::support( *body, dir );
	uint8_t best = 0;
	float most = limen::vector::dot( points[0], dir );
	for ( uint8_t i = 1; i < count; ++i ) {
		const float d = limen::vector::dot( points[i], dir );
		if ( d > most ) { most = d; best = i; }
	}
	return points[best];
}
pod::Vector3f impl::Core::any() const {
	if ( body ) return ( body->bounds.min + body->bounds.max ) * 0.5f;
	pod::Vector3f sum = {};
	for ( uint8_t i = 0; i < count; ++i ) sum += points[i];
	return count ? sum / (float) count : sum;
}
impl::Core impl::coreOf( const pod::PhysicsBody& body ) {
	Core core;
	switch ( body.collider.type ) {
		case pod::ShapeType::SPHERE: core.points[0] = impl::getTransform( body ).position; core.count = 1; core.radius = impl::radiusOf( body ); break;
		case pod::ShapeType::CAPSULE: { const auto [ a, b ] = impl::getCapsuleSegment( body ); core.points[0] = a; core.points[1] = b; core.count = 2; core.radius = impl::radiusOf( body ); } break;
		case pod::ShapeType::TRIANGLE: for ( uint8_t i = 0; i < 3; ++i ) core.points[i] = body.collider.triangle.points[i]; core.count = 3; break;
		default: core.body = &body; break; // (a box, a hull: its support)
	}
	return core;
}
impl::Core impl::coreOf( const pod::Triangle& triangle ) {
	Core core;
	for ( uint8_t i = 0; i < 3; ++i ) core.points[i] = triangle.points[i];
	core.count = 3;
	return core;
}

namespace {
	struct Vertex { pod::Vector3f w, b; }; // a - b, and b
	float length2( const pod::Vector3f& v ) { return limen::vector::dot( v, v ); }

	// the point of a triangle's nearest the origin (Ericson's ClosestPtPointTriangle), the triangle cut down to the part that holds it
	pod::Vector3f nearestOfTriangle( Vertex* s, int& n, float* weights ) {
		const auto a = s[0].w, b = s[1].w, c = s[2].w;
		const auto ab = b - a, ac = c - a;
		const float d1 = -limen::vector::dot( ab, a ), d2 = -limen::vector::dot( ac, a );
		if ( d1 <= 0.0f && d2 <= 0.0f ) { n = 1; weights[0] = 1.0f; return a; }
		const float d3 = -limen::vector::dot( ab, b ), d4 = -limen::vector::dot( ac, b );
		if ( d3 >= 0.0f && d4 <= d3 ) { s[0] = s[1]; n = 1; weights[0] = 1.0f; return b; }
		const float vc = d1 * d4 - d3 * d2;
		if ( vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f ) { const float v = d1 / ( d1 - d3 ); n = 2; weights[0] = 1.0f - v; weights[1] = v; return a + ab * v; }
		const float d5 = -limen::vector::dot( ab, c ), d6 = -limen::vector::dot( ac, c );
		if ( d6 >= 0.0f && d5 <= d6 ) { s[0] = s[2]; n = 1; weights[0] = 1.0f; return c; }
		const float vb = d5 * d2 - d1 * d6;
		if ( vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f ) { const float w = d2 / ( d2 - d6 ); s[1] = s[2]; n = 2; weights[0] = 1.0f - w; weights[1] = w; return a + ac * w; }
		const float va = d3 * d6 - d5 * d4;
		if ( va <= 0.0f && ( d4 - d3 ) >= 0.0f && ( d5 - d6 ) >= 0.0f ) {
			const float w = ( d4 - d3 ) / ( ( d4 - d3 ) + ( d5 - d6 ) );
			s[0] = s[1]; s[1] = s[2]; n = 2; weights[0] = 1.0f - w; weights[1] = w;
			return b + ( c - b ) * w;
		}
		const float denominator = va + vb + vc;
		if ( std::fabs( denominator ) < 1.0e-20f ) { n = 1; weights[0] = 1.0f; return a; } // (no area)
		const float v = vb / denominator, w = vc / denominator;
		n = 3; weights[0] = 1.0f - v - w; weights[1] = v; weights[2] = w;
		return a + ab * v + ac * w;
	}
	// the point of the simplex (1 to 4 of them) nearest the origin, the simplex cut down to the least of it that holds that point, with their
	// weights; 4 left: the origin is inside
	pod::Vector3f nearest( Vertex* s, int& n, float* weights ) {
		switch ( n ) {
			case 1: weights[0] = 1.0f; return s[0].w;
			case 2: {
				const auto ab = s[1].w - s[0].w;
				const float span = length2( ab );
				const float t = span > 1.0e-20f ? -limen::vector::dot( s[0].w, ab ) / span : 0.0f;
				if ( t <= 0.0f ) { n = 1; weights[0] = 1.0f; return s[0].w; }
				if ( t >= 1.0f ) { s[0] = s[1]; n = 1; weights[0] = 1.0f; return s[0].w; }
				weights[0] = 1.0f - t; weights[1] = t;
				return s[0].w + ab * t;
			}
			case 3: return nearestOfTriangle( s, n, weights );
			default: {
				// of each face the origin is outside of (or a flat one's), its nearest; none: inside
				static const int FACES[4][4] = { { 0, 1, 2, 3 }, { 0, 2, 3, 1 }, { 0, 3, 1, 2 }, { 1, 3, 2, 0 } }; // (three, and the one opposite)
				float best = FLT_MAX; pod::Vector3f out = {}; Vertex kept[3]; int keptCount = 0; float keptWeights[3] = {};
				for ( const auto& face : FACES ) {
					const auto& a = s[face[0]].w; const auto& b = s[face[1]].w; const auto& c = s[face[2]].w; const auto& d = s[face[3]].w;
					const auto normal = limen::vector::cross( b - a, c - a );
					const float origin = -limen::vector::dot( a, normal ), other = limen::vector::dot( d - a, normal );
					if ( std::fabs( other ) > 1.0e-12f && origin * other >= 0.0f ) continue; // (on the inner side of it)
					Vertex tri[3] = { s[face[0]], s[face[1]], s[face[2]] }; int count = 3; float w[3];
					const auto p = nearestOfTriangle( tri, count, w );
					const float distance = length2( p );
					if ( distance < best ) { best = distance; out = p; keptCount = count; for ( int i = 0; i < count; ++i ) { kept[i] = tri[i]; keptWeights[i] = w[i]; } }
				}
				if ( !keptCount ) return {};
				n = keptCount;
				for ( int i = 0; i < n; ++i ) { s[i] = kept[i]; weights[i] = keptWeights[i]; }
				return out;
			}
		}
	}
}

impl::Separation impl::separation( const Core& A, const pod::Vector3f& shift, const Core& B ) {
	Separation out;
	auto supportOf = [&]( const pod::Vector3f& d ) { Vertex v; v.b = B.support( -d ); v.w = A.support( d ) + shift - v.b; return v; };
	Vertex s[4]; int n = 1; float weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	pod::Vector3f v = A.any() + shift - B.any();
	if ( length2( v ) < 1.0e-12f ) v = { 1, 0, 0 };
	s[0] = supportOf( -v );
	v = s[0].w;
	for ( int iteration = 0; iteration < 64; ++iteration ) {
		const float vv = length2( v );
		if ( vv < 1.0e-12f ) { out.overlap = true; return out; }
		const Vertex w = supportOf( -v );
		// none nearer along it: done
		if ( vv - limen::vector::dot( v, w.w ) <= 1.0e-6f * vv ) break;
		bool again = false;
		for ( int i = 0; i < n; ++i ) if ( length2( s[i].w - w.w ) < 1.0e-12f ) again = true;
		if ( again ) break;
		s[n++] = w;
		v = nearest( s, n, weights );
		if ( n == 4 ) { out.overlap = true; return out; }
	}
	out.distance = std::sqrt( length2( v ) );
	if ( out.distance < 1.0e-6f ) { out.overlap = true; return out; }
	out.normal = v / out.distance;
	for ( int i = 0; i < n; ++i ) out.onB += s[i].b * weights[i];
	return out;
}

namespace {
	struct Met { float at = -1.0f; pod::Vector3f normal = {}, point = {}; };
	// how far along `way` (a unit way, up to `length`) A, moved by `start` first, comes within `margin` of B; at < 0: not on the way
	Met advance( const impl::Core& A, const pod::Vector3f& start, const pod::Vector3f& way, float length, const impl::Core& B, float margin ) {
		Met met;
		float t = 0.0f;
		for ( int iteration = 0; iteration < 32; ++iteration ) {
			const auto d = impl::separation( A, start + way * t, B );
			// cores in each other: as it starts, let out; later (a hair past, by rounding) where it was last
			if ( d.overlap ) { if ( t > 0.0f ) met.at = t; return met; }
			const float closing = -limen::vector::dot( way, d.normal );
			// not coming nearer: it never will (a convex pair's distance goes on as it goes now)
			if ( closing <= 1.0e-6f ) return met;
			const float gap = d.distance - margin;
			met.normal = d.normal; met.point = d.onB;
			if ( gap <= 1.0e-4f ) { met.at = t; return met; }
			t += gap / closing;
			if ( t > length ) return Met{};
		}
		met.at = t; // (still closing in after as many steps: there, near enough)
		return met;
	}
	// a plane's: its normal and offset
	Met advancePlane( const impl::Core& A, const pod::Vector3f& start, const pod::Vector3f& way, float length, const pod::PhysicsBody& plane, float margin ) {
		Met met;
		const auto& n = plane.collider.plane.normal;
		const auto lowest = A.support( -n ) + start;
		const float gap = limen::vector::dot( lowest, n ) - plane.collider.plane.offset - A.radius - margin;
		const float closing = -limen::vector::dot( way, n );
		if ( closing <= 1.0e-6f ) return met;
		const float t = std::max( 0.0f, gap / closing );
		if ( t > length ) return met;
		met.at = t; met.normal = n; met.point = lowest + way * t - n * ( A.radius + margin );
		return met;
	}
}

pod::RayQuery limen::physics::sweep( const pod::PhysicsBody& shape, const pod::Vector3f& start, const pod::Vector3f& motion, const limen::physics::World& world, uint32_t mask, float skin, bool (*meets)( const pod::PhysicsBody& ) ) {
	pod::RayQuery out;
	out.invoker = &shape;
	const float length = limen::vector::norm( motion );
	out.contact.penetration = length;
	const pod::Vector3f way = length > 1.0e-7f ? motion / length : pod::Vector3f{ 0, -1, 0 };
	const auto core = impl::coreOf( shape );
	// where it may go: its bounds from the start to the end, and the skin
	pod::AABB swept = { shape.bounds.min + start, shape.bounds.max + start };
	for ( int axis = 0; axis < 3; ++axis ) {
		if ( motion[axis] < 0.0f ) swept.min[axis] += motion[axis]; else swept.max[axis] += motion[axis];
		swept.min[axis] -= skin; swept.max[axis] += skin;
	}
	// the opening it is in: its hole is not there, its lining is
	limen::stl::vector<impl::OpenPortal> open;
	const impl::OpenPortal* in = NULL;
	if ( shape.portal && world.portals.count.load() ) {
		impl::openPortals( world, open );
		for ( const auto& portal : open ) if ( portal.self.id == shape.portal ) in = &portal;
	}
	auto take = [&]( const Met& met, const pod::PhysicsBody* body, uint32_t feature ) {
		if ( met.at < 0.0f || met.at >= out.contact.penetration ) return;
		if ( in && body && body->portal != in->self.id && impl::portalCarved( in->self, met.point ) ) return;
		out.hit = true;
		out.body = body;
		out.contact.penetration = met.at;
		out.contact.normal = met.normal;
		out.contact.point = met.point;
		out.contact.featureA = feature;
	};

	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	candidates.clear();
	impl::queryBVHPlace( world.dynamicBvh, swept, candidates );
	if ( limen::physics::settings.useSplitBvhs ) impl::queryBVHPlace( world.staticBvh, swept, candidates );
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, triangles);
	for ( auto i : candidates ) {
		const auto* b = world.bodies[i];
		if ( b == &shape || !( b->collider.category & mask ) || ( meets && !meets( *b ) ) ) continue;
		// (what never meets it: of its group and passed, or spared, as impl::shouldCollide)
		if ( shape.collider.group != 0 && shape.collider.group == b->collider.group && ( ( ( shape.collider.groupIgnores >> b->collider.groupIndex ) & 1 ) || ( ( b->collider.groupIgnores >> shape.collider.groupIndex ) & 1 ) ) ) continue;
		if ( ( shape.spared && b->object && shape.spared == b->object->uid() ) || ( b->spared && shape.object && b->spared == shape.object->uid() ) ) continue;
		switch ( b->collider.type ) {
			case pod::ShapeType::PLANE: take( ::advancePlane( core, start, way, length, *b, skin ), b, (uint32_t) -1 ); break;
			case pod::ShapeType::MESH: {
				if ( !b->collider.mesh.bvh || !b->collider.mesh.mesh ) break;
				triangles.clear();
				impl::queryBVH( *b->collider.mesh.bvh, impl::transformAabbToLocal( swept, impl::getTransform( *b ) ), triangles );
				for ( auto id : triangles ) {
					const auto triangle = impl::fetchTriangle( *b->collider.mesh.mesh, id, *b );
					take( ::advance( core, start, way, length, impl::coreOf( triangle ), core.radius + skin ), b, (uint32_t) id );
				}
			} break;
			default: {
				// (a compound hull piece by piece, as its contacts are: its whole's support is the hull of all its pieces, which what stands among
				// them, by a step in an elevator shaft's floor, is inside of, and let out of)
				if ( b->collider.type == pod::ShapeType::CONVEX_HULL && b->viewIndex < 0 && b->collider.convexHull.bvh && b->collider.convexHull.mesh && b->collider.convexHull.mesh->buffer_views.size() > 1 ) {
					STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, pieces);
					impl::hullViewsNear( *b, swept, pieces );
					for ( auto piece : pieces ) {
						const auto view = impl::physicsBodyHullView( *b, (int32_t) piece );
						const auto other = impl::coreOf( view );
						take( ::advance( core, start, way, length, other, core.radius + other.radius + skin ), b, (uint32_t) piece );
					}
					break;
				}
				const auto other = impl::coreOf( *b );
				take( ::advance( core, start, way, length, other, core.radius + other.radius + skin ), b, (uint32_t) -1 );
			} break;
		}
	}
	if ( in ) {
		static thread_local pod::PhysicsBody lining[impl::PORTAL_LINING];
		static thread_local pod::Transform<> transforms[impl::PORTAL_LINING];
		impl::portalLining( in->self, lining, transforms );
		for ( auto& wall : lining ) if ( wall.collider.category & mask ) {
			wall.bounds = impl::computeAABB( wall );
			take( ::advance( core, start, way, length, impl::coreOf( wall ), core.radius + skin ), NULL, (uint32_t) -1 );
		}
	}
	return out;
}
