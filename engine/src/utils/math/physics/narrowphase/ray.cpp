#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

bool impl::rayTriangleIntersect( const pod::Ray& ray, const pod::Triangle& tri, float& t, float& u, float& v ) {
	auto edge1 = tri.points[1] - tri.points[0];
	auto edge2 = tri.points[2] - tri.points[0];
	auto h = limen::vector::cross( ray.direction, edge2 );
	float a = limen::vector::dot( edge1, h );
	
	if ( fabs(a) < EPS ) return false;
	
	float f = 1.0f / a;
	auto s = ray.origin - tri.points[0];
	u = f * limen::vector::dot( s, h );
	if ( u < 0.0f || u > 1.0f ) return false;
	
	auto q = limen::vector::cross( s, edge1 );
	v = f * limen::vector::dot( ray.direction, q );
	if (v < 0.0f || u + v > 1.0f) return false;
	
	t = f * limen::vector::dot( edge2, q );
	return ( t > EPS );
}

bool impl::rayAabbIntersect( const pod::Ray& ray, const pod::AABB& box, float& tMin, float& tMax ) {
	tMin = 0.0f;
	tMax = FLT_MAX;

	for ( auto i = 0; i < 3; ++i ) {
		float minB = box.min[i];
		float maxB = box.max[i];

		// inflate degenerate slab
		if ( fabs(maxB - minB) < 1e-6f) {
			maxB += 1e-6f;
			minB -= 1e-6f;
		}

		float invD = 1.0f / ray.direction[i];
		float t0 = ( minB - ray.origin[i] ) * invD;
		float t1 = ( maxB - ray.origin[i] ) * invD;

		if ( invD < 0.0f ) std::swap(t0, t1);

		tMin = std::max(tMin, t0);
		tMax = std::min(tMax, t1);

		if ( tMax <= tMin ) return false;
	}
	return true;
}

bool impl::rayAabbIntersect( const pod::Ray& ray, const pod::qAABB& qbox, const pod::AABB& root, float& tMin, float& tMax ) {
	pod::AABB box = impl::dequantizeAABB( qbox, root );
	return impl::rayAabbIntersect( ray, box, tMin, tMax );
}

bool impl::rayAabb( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	float tMin = 0.0f;
	float tMax = FLT_MAX;

	if ( !impl::rayAabbIntersect( ray, body.bounds, tMin, tMax ) ) return false;

	if ( tMin < rayHit.contact.penetration ) {
		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.point = ray.origin + ray.direction * tMin;
		rayHit.contact.penetration = tMin;

		auto local = rayHit.contact.point - (body.bounds.min + body.bounds.max) * 0.5f;
		auto extents = (body.bounds.max - body.bounds.min) * 0.5f;
		auto absLocal = limen::vector::abs( local );

		if ( tMin <= 0.0f ) {
			// starts inside: hits where it starts (distance 0, see raySphere) and has no face, so the normal is back along the ray
			rayHit.contact.normal = -ray.direction;
		} else if ( absLocal.x > absLocal.y && absLocal.x > absLocal.z ) {
			rayHit.contact.normal = { (local.x > 0 ? 1.0f : -1.0f), 0, 0 };
		} else if ( absLocal.y > absLocal.z ) {
			rayHit.contact.normal = { 0, (local.y > 0 ? 1.0f : -1.0f), 0 };
		} else {
			rayHit.contact.normal = { 0, 0, (local.z > 0 ? 1.0f : -1.0f) };
		}
	}
	return true;
}
bool impl::rayObb( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	auto tA = impl::getTransform( body );

	// in the box's frame, turned back but scaled: distances along it are the world's
	auto turned = tA;
	turned.scale = { 1, 1, 1 };
	pod::Ray localRay;
	localRay.origin = impl::applyInverse( turned, ray.origin );
	localRay.direction = limen::quaternion::rotate( limen::quaternion::inverse(tA.orientation), ray.direction );

	const auto obb = impl::scaledObb( body.collider.obb, tA.scale );
	auto box = impl::obbToAabb( obb );

	float tMin, tMax;
	if ( !impl::rayAabbIntersect( localRay, box, tMin, tMax ) ) return false;

	if ( tMin < rayHit.contact.penetration ) {
		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.penetration = tMin;

		rayHit.contact.point = ray.origin + ray.direction * tMin;

		auto localPoint = localRay.origin + localRay.direction * tMin;
		auto localDelta = localPoint - obb.center;
		auto absDelta = limen::vector::abs( localDelta / obb.extent );

		pod::Vector3f localNormal = {0,0,0};
		if ( absDelta.x > absDelta.y && absDelta.x > absDelta.z ) localNormal.x = localDelta.x > 0 ? 1.0f : -1.0f;
		else if ( absDelta.y > absDelta.z ) localNormal.y = localDelta.y > 0 ? 1.0f : -1.0f;
		else localNormal.z = localDelta.z > 0 ? 1.0f : -1.0f;

		rayHit.contact.normal = tMin <= 0.0f ? -ray.direction : limen::vector::normalize( limen::quaternion::rotate( tA.orientation, localNormal ) ); // inside: see rayAabb
	}
	return true;
}
bool impl::raySphere( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	auto center = impl::getPosition(body);
	float r = impl::radiusOf( body );

	// vector from sphere center to ray origin
	auto oc = ray.origin - center;

	float a = limen::vector::dot( ray.direction, ray.direction );
	float b = 2.0f * limen::vector::dot( oc, ray.direction );
	float c = limen::vector::dot( oc, oc ) - r*r;

	// ray starting inside hits at distance 0 with the way back as normal
	if ( c <= 0.0f ) {
		if ( 0.0f >= rayHit.contact.penetration ) return false;
		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.point = ray.origin;
		rayHit.contact.normal = -ray.direction;
		rayHit.contact.penetration = 0.0f;
		return true;
	}

	float disc = b*b - 4*a*c;

	if ( disc < 0 ) return false;

	float sqrtDisc = std::sqrt(disc);
	float t0 = (-b - sqrtDisc) / (2*a);
	float t1 = (-b + sqrtDisc) / (2*a);

	float t = ( t0 >= 0 ) ? t0 : t1;

	if ( t < 0 ) return false; // both behind ray

	// compare against current best hit
	if ( t >= rayHit.contact.penetration ) return false;

	// record hit
	rayHit.hit = true;
	rayHit.body = &body;
	rayHit.contact.point = ray.origin + ray.direction*t;
	rayHit.contact.normal = limen::vector::normalize( rayHit.contact.point - center );
	rayHit.contact.penetration = t;
	return true;
}
bool impl::rayPlane( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	auto& normal = body.collider.plane.normal;
	float offset = body.collider.plane.offset;

	float denom = limen::vector::dot( normal, ray.direction );
	if ( fabs(denom) < EPS ) return false; // parallel

	float t = (offset - limen::vector::dot( normal, ray.origin )) / denom;
	if ( t < 0.0f ) return false; // behind ray start
	if ( t >= rayHit.contact.penetration ) return false; // existing hit is closer

	// record hit
	rayHit.hit = true;
	rayHit.body = &body;
	rayHit.contact.point = ray.origin + ray.direction * t;
	rayHit.contact.normal = normal * ( denom < 0.0f ? 1.0f : -1.0f ); // face ray
	rayHit.contact.penetration = t;
	return true;
}
bool impl::rayCapsule( const pod::Ray& ray, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	auto [ p1, p2 ] = impl::getCapsuleSegment( body );
	float r = impl::radiusOf( body );

	auto d = p2 - p1;			// segment direction
	auto m = ray.origin - p1;
	auto n = ray.direction;

	{
		auto closest = impl::closestPointOnSegment( ray.origin, p1, p2 );
		if ( limen::vector::magnitude( ray.origin - closest ) <= r * r ) {
			if ( 0.0f >= rayHit.contact.penetration ) return false;
			rayHit.hit = true;
			rayHit.body = &body;
			rayHit.contact.point = ray.origin;
			rayHit.contact.normal = -n;
			rayHit.contact.penetration = 0.0f;
			return true;
		}
	}

	float md = limen::vector::dot(m, d);
	float nd = limen::vector::dot(n, d);
	float dd = limen::vector::dot(d, d);

	// coeffs for intersection with infinite cylinder
	float a = dd - nd*nd;
	float k = limen::vector::dot(m, m) - r*r;
	float c = dd * k - md*md;

	float b = dd * limen::vector::dot(m,n) - nd*md;
	float discr = b*b - a*c;
	if ( fabs(a) < EPS || discr < 0.0f ) return false;

	float t = (-b - std::sqrt(discr)) / a;  // nearer hit

	if ( t < 0 || t > rayHit.contact.penetration ) return false; // clipped by range

	// check hit actually lies within segment caps
	float y = md + t*nd;
	if ( y < 0.0f || y > dd ) {
		// check against spherical caps instead
		float tSphere = FLT_MAX;
		bool hit = false;

		for ( auto center : {p1, p2} ) {
			auto oc = ray.origin - center;
			float b = limen::vector::dot(oc, n);
			float c = limen::vector::dot(oc, oc) - r*r;
			float disc = b*b - c;
			if ( disc >= 0 ) {
				float tTmp = -b - std::sqrt(disc);
				if ( tTmp >= 0 && tTmp < tSphere ) {
					tSphere = tTmp;
					hit = true;
				}
			}
		}
		if ( !hit || tSphere > rayHit.contact.penetration ) return false;

		t = tSphere;
	}

	// register hit
	if ( t < rayHit.contact.penetration ) {
		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.point = ray.origin + n * t;
		rayHit.contact.penetration = t;

		// normal: from capsule axis to hit point
		auto closest = impl::closestPointOnSegment( rayHit.contact.point, p1, p2 );
		auto normal = limen::vector::normalize( rayHit.contact.point - closest );
		rayHit.contact.normal = normal;
	}
	return true;
}

bool impl::rayMesh( const pod::Ray& r, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	const auto& bvh  = *body.collider.mesh.bvh;
	const auto& meshData = *body.collider.mesh.mesh;

	const auto transform = impl::getTransform( body );

	// the ray in the mesh's own space, its direction scaled as its origin is: a point along it at t is the world's at t
	pod::Ray ray;
	ray.origin	= impl::applyInverse( transform, r.origin );
	ray.direction = limen::quaternion::rotate( limen::quaternion::inverse( transform.orientation ), r.direction ) / transform.scale;

	thread_local limen::stl::vector<pod::BVH::index_t> candidates;
	candidates.clear();
	impl::queryBVH( bvh, ray, candidates );

	for ( auto packedID : candidates ) {
		auto [ viewID, triID ] = pod::BVH::unpackID( packedID );
		auto tri = limen::mesh::fetchTriangle( meshData, viewID, triID );

		float t, u, v;
		if ( !impl::rayTriangleIntersect( ray, tri, t, u, v ) ) continue;
		if ( t >= rayHit.contact.penetration ) continue;

		auto l = ray.origin + ray.direction * t;
		auto n = impl::triangleNormal( tri );

		// push back to world
		auto p = impl::apply( transform, l);
		n = limen::quaternion::rotate( transform.orientation, n );

		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.point = p;
		rayHit.contact.normal = n;
		rayHit.contact.penetration = t;
		rayHit.contact.featureA = packedID; // could instead pack featureA and featureB with unpacked IDs, but nothing uses this right now
	}

	return rayHit.hit;
}

// a ray through a body's convex pieces (each a buffer view of its hull mesh, closed), each clipped by its faces' planes (turned out from its middle): in
// the piece from where it has gone into the last face's side to where it comes out of the first; one that starts in a piece hits where it starts
bool impl::rayHull( const pod::Ray& r, const pod::PhysicsBody& body, pod::RayQuery& rayHit ) {
	const auto& bvh  = *body.collider.convexHull.bvh;
	const auto& meshData = *body.collider.convexHull.mesh;

	const auto transform = impl::getTransform( body );

	// the ray in the hull's own space, its direction scaled as its origin is: a point along it at t is the world's at t
	pod::Ray ray;
	ray.origin	= impl::applyInverse( transform, r.origin );
	ray.direction = limen::quaternion::rotate( limen::quaternion::inverse( transform.orientation ), r.direction ) / transform.scale;

	// the pieces its BVH's triangles near the ray are of (a hull's BVH is of its triangles, their IDs packed with their piece's, as hullViewsNear
	// reads them: taken for pieces, all but the first triangle's were none, and a ray met the hull only through that one's bounds)
	thread_local limen::stl::vector<pod::BVH::index_t> candidates, pieces;
	candidates.clear(); pieces.clear();
	impl::queryBVH( bvh, ray, candidates );
	for ( auto candidate : candidates ) {
		const auto viewID = pod::BVH::unpackID( candidate ).first;
		if ( std::find( pieces.begin(), pieces.end(), viewID ) == pieces.end() ) pieces.emplace_back( viewID );
	}

	for ( auto viewID : pieces ) {
		if ( viewID >= meshData.buffer_views.size() ) continue;
		const auto& view = meshData.buffer_views[viewID];
		auto& indices = view["index"];
		auto& positions = view["position"];
		if ( view.vertex.count == 0 ) continue;
		pod::Vector3f middle = {};
		for ( size_t i = 0; i < view.vertex.count; ++i ) middle += limen::mesh::fetchVertex( view, positions, i );
		middle /= (float) view.vertex.count;

		float enter = -FLT_MAX, leave = FLT_MAX;
		pod::Vector3f entered = {};
		bool faces = false, outside = false;
		for ( size_t i = 0, slots = limen::mesh::triangleSlots( view ); i < slots && !outside; ++i ) {
			if ( !limen::mesh::isTriangle( view, indices, i ) ) continue;
			const auto tri = limen::mesh::fetchTriangle( view, indices, positions, i );
			auto n = limen::vector::cross( tri.points[1] - tri.points[0], tri.points[2] - tri.points[0] );
			const float length = limen::vector::norm( n );
			if ( length < 1.0e-12f ) continue;
			n /= length;
			if ( limen::vector::dot( n, middle - tri.points[0] ) > 0.0f ) n = -n;
			const float away = limen::vector::dot( n, ray.origin - tri.points[0] ), toward = limen::vector::dot( n, ray.direction );
			faces = true;
			if ( std::fabs( toward ) < 1.0e-12f ) { outside = away > 0.0f; continue; } // (along the face: out of the piece if on its outside)
			const float t = -away / toward;
			if ( toward < 0.0f ) { if ( t > enter ) { enter = t; entered = n; } }
			else leave = std::min( leave, t );
		}
		if ( !faces || outside || enter > leave || leave < 0.0f ) continue;
		const bool inside = enter < 0.0f;
		const float t = inside ? 0.0f : enter;
		if ( t >= rayHit.contact.penetration ) continue;

		rayHit.hit = true;
		rayHit.body = &body;
		rayHit.contact.point = r.origin + r.direction * t;
		rayHit.contact.normal = inside ? -r.direction : limen::vector::normalize( limen::quaternion::rotate( transform.orientation, entered / transform.scale ) );
		rayHit.contact.penetration = t;
		rayHit.contact.featureA = viewID;
	}

	return rayHit.hit;
}

void impl::drawRay( const pod::Ray& ray, const pod::RayQuery& query ) {
	auto& start = ray.origin;
	auto  end = ray.origin + ray.direction * query.contact.penetration;

	limen::debug::addLine( start, end, query.hit ? pod::Vector4f{ 0, 1, 0, 1 } : pod::Vector4f{ 1, 0, 0, 1 } );
}

pod::RayQuery limen::physics::rayCast( const pod::Ray& ray, const pod::PhysicsBody& body, float maxDistance, uint32_t mask ) {
	return rayCast( ray, body.world ? *body.world : limen::physics::getWorld(), &body, maxDistance, mask );
}
pod::RayQuery limen::physics::rayCast( const pod::Ray& ray, const limen::physics::World& world, float maxDistance, uint32_t mask ) {
	return rayCast( ray, world, NULL, maxDistance, mask );
}
namespace {
	// what it meets of the world's bodies, portals or not; `in`: the opening the caster is in, whose hole is open for it and whose lining is there, as
	// for its contacts (a step up into a portal above the floor finds the edge of its opening, not the wall it is in)
	pod::RayQuery cast( const pod::Ray& ray, const limen::physics::World& world, const pod::PhysicsBody* body, float maxDistance, uint32_t mask, const impl::OpenPortal* in = NULL, bool (*meets)( const pod::PhysicsBody& ) = NULL ) {
	pod::RayQuery rayHit;
	rayHit.invoker = body;
	rayHit.contact.penetration = maxDistance;

	auto& dynamicBvh = world.dynamicBvh;
	auto& staticBvh = world.staticBvh;
	auto& bodies = world.bodies;

	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( dynamicBvh, ray, candidates );
	if ( limen::physics::settings.useSplitBvhs ) impl::queryBVH( staticBvh, ray, candidates );


	for ( auto i : candidates ) {
		auto* b = bodies[i];
		
		if ( body == b ) continue;

		if ( !(b->collider.category & mask) ) continue;
		if ( meets && !meets( *b ) ) continue;

		pod::RayQuery one = rayHit;
		one.hit = false;
		switch ( b->collider.type ) {
			case pod::ShapeType::AABB: impl::rayAabb( ray, *b, one ); break;
			case pod::ShapeType::OBB: impl::rayObb( ray, *b, one ); break;
			case pod::ShapeType::SPHERE: impl::raySphere( ray, *b, one ); break;
			case pod::ShapeType::PLANE: impl::rayPlane( ray, *b, one ); break;
			case pod::ShapeType::CAPSULE: impl::rayCapsule( ray, *b, one ); break;
			case pod::ShapeType::MESH: impl::rayMesh( ray, *b, one ); break;
			case pod::ShapeType::CONVEX_HULL: impl::rayHull( ray, *b, one ); break;
		}
		if ( !one.hit ) continue;
		// (what is in the opening too is there for it)
		if ( in && b->portal != in->self.id && impl::portalCarved( in->self, ray.origin + ray.direction * one.contact.penetration ) ) continue;
		rayHit = one;
	}
	// (the lining's bodies kept until the next ray of this thread: what it met is one of them, of no object)
	if ( in ) {
		static thread_local pod::PhysicsBody lining[impl::PORTAL_LINING];
		static thread_local pod::Transform<> transforms[impl::PORTAL_LINING];
		impl::portalLining( in->self, lining, transforms );
		for ( auto& wall : lining ) if ( wall.collider.category & mask ) impl::rayObb( ray, wall, rayHit );
	}
	
	return rayHit;
	}
	// the open portal a caster is in, NULL none
	const impl::OpenPortal* inOf( const limen::stl::vector<impl::OpenPortal>& open, const pod::PhysicsBody* body ) {
		if ( !body || !body->portal ) return NULL;
		for ( const auto& portal : open ) if ( portal.self.id == body->portal ) return &portal;
		return NULL;
	}
}
pod::RayQuery limen::physics::rayCast( const pod::Ray& ray, const limen::physics::World& world, const pod::PhysicsBody* body, float maxDistance, uint32_t mask ) {
	return rayCast( ray, world, body, maxDistance, mask, NULL );
}
pod::RayQuery limen::physics::rayCast( const pod::Ray& ray, const limen::physics::World& world, const pod::PhysicsBody* body, float maxDistance, uint32_t mask, bool (*meets)( const pod::PhysicsBody& ) ) {
	limen::stl::vector<impl::OpenPortal> open;
	if ( world.portals.count.load() ) impl::openPortals( world, open );
	const auto* in = ::inOf( open, body );
	auto rayHit = ::cast( ray, world, body, maxDistance, mask, in, meets );
	// from behind the opening its caster is in, within it: what is past its partner, brought back (as its contacts meet it: a floor out of a lower
	// partner is a step up in the way through); only what is in front of the partner, where this side's tunnel is
	if ( in && in->leads ) {
		const auto& p = in->self;
		const auto local = limen::quaternion::rotate( limen::quaternion::inverse( p.orientation ), ray.origin - p.position );
		if ( local.z < 0.0f && std::fabs( local.x ) < p.half.x && std::fabs( local.y ) < p.half.y ) {
			const auto& t = in->through;
			pod::Ray far;
			far.origin = t.position + limen::quaternion::rotate( t.orientation, ray.origin );
			far.direction = limen::quaternion::rotate( t.orientation, ray.direction );
			auto there = ::cast( far, world, body, std::min( maxDistance, rayHit.contact.penetration ), mask, NULL, meets );
			const auto out = limen::quaternion::rotate( in->partner.orientation, pod::Vector3f{ 0, 0, 1 } );
			const auto at = far.origin + far.direction * there.contact.penetration;
			if ( there.hit && there.contact.penetration < rayHit.contact.penetration && limen::vector::dot( at - in->partner.position, out ) > 0.01f ) {
				there.contact.point = ray.origin + ray.direction * there.contact.penetration;
				there.contact.normal = limen::quaternion::rotate( limen::quaternion::inverse( t.orientation ), there.contact.normal );
				rayHit = there;
			}
		}
	}
	// into an opening before what it meets: what is behind it is not there, nothing is met (rayCastThrough goes on out of its partner)
	if ( !open.empty() ) {
		float at = 0.0f;
		if ( impl::portalEntered( open, ray, std::min( maxDistance, rayHit.contact.penetration + 1.0e-3f ), at ) ) {
			rayHit = {};
			rayHit.invoker = body;
			rayHit.contact.penetration = maxDistance;
		}
	}
	if ( limen::physics::settings.debugDraw.rays ) impl::drawRay( ray, rayHit );
	return rayHit;
}
pod::RayQuery limen::physics::rayCastThrough( const pod::Ray& ray, const limen::physics::World& world, const pod::PhysicsBody* body, float maxDistance, uint32_t mask, pod::Ray* last, uint32_t passes ) {
	limen::stl::vector<impl::OpenPortal> open;
	impl::openPortals( world, open );
	pod::Ray segment = ray;
	float travelled = 0.0f;
	for ( uint32_t passed = 0; ; ++passed ) {
		auto rayHit = ::cast( segment, world, body, maxDistance - travelled, mask, passed ? NULL : ::inOf( open, body ) );
		float at = 0.0f;
		const auto* portal = open.empty() ? NULL : impl::portalEntered( open, segment, std::min( maxDistance - travelled, rayHit.contact.penetration + 1.0e-3f ), at );
		if ( !portal || passed >= passes ) {
			// (past as many as it may pass: nothing met, as a ray that stops at one)
			if ( portal ) { rayHit = {}; rayHit.invoker = body; rayHit.contact.penetration = maxDistance - travelled; }
			if ( limen::physics::settings.debugDraw.rays ) impl::drawRay( segment, rayHit );
			if ( rayHit.hit ) rayHit.contact.point = segment.origin + segment.direction * rayHit.contact.penetration;
			rayHit.contact.penetration += travelled;
			if ( last ) *last = segment;
			return rayHit;
		}
		if ( limen::physics::settings.debugDraw.rays ) { pod::RayQuery shown; shown.contact.penetration = at; impl::drawRay( segment, shown ); }
		// on out of its partner, a hair in front of it
		const auto& t = portal->through;
		const auto out = limen::quaternion::rotate( portal->partner.orientation, pod::Vector3f{ 0, 0, 1 } );
		segment.origin = t.position + limen::quaternion::rotate( t.orientation, segment.origin + segment.direction * at ) + out * 1.0e-3f;
		segment.direction = limen::quaternion::rotate( t.orientation, segment.direction );
		travelled += at;
	}
}

float limen::physics::occlusion( const pod::Vector3f& to, const pod::Vector3f& from ) {
	pod::Vector3f dir = from - to;
	float mag = limen::vector::magnitude( dir );
	if ( mag <= EPS ) return 1.0f;
	float dist = std::sqrt( mag );
	dir /= dist;

	pod::Ray ray;
	ray.origin = from;
	ray.direction = dir;

	pod::RayQuery hit = limen::physics::rayCast( ray, limen::physics::getWorld(), dist, pod::Collider::MASK_PHYSICAL );

	if ( hit.contact.penetration >= dist ) return 1.0f;

	auto materialName = limen::physics::getRayMaterialName( hit );
	return impl::getMaterialTransmittance( materialName );
}
limen::stl::string limen::physics::getRayMaterialName( const pod::RayQuery& query ) {
	return impl::getMaterialName( *query.body, query.contact.featureA );
}

pod::AcousticBounce limen::physics::acousticReflection( const pod::Vector3f& sourcePos, const pod::Vector3f& rayDirection, const pod::Vector3f& listenerPos, float maxDistance ) {
	pod::AcousticBounce result;

	pod::Ray primaryRay;
	primaryRay.origin = sourcePos;
	primaryRay.direction = rayDirection;

	pod::RayQuery firstHit = limen::physics::rayCast( primaryRay, limen::physics::getWorld(), maxDistance, pod::Collider::MASK_PHYSICAL );

	if ( firstHit.contact.penetration >= maxDistance ) return result;

	auto materialName = limen::physics::getRayMaterialName( firstHit );
	float transmittance = impl::getMaterialTransmittance( materialName );

	float reflectance = 1.0f - transmittance;

	pod::Vector3f N = firstHit.contact.normal;
	pod::Vector3f D = rayDirection;

	float dotProduct = limen::vector::dot( D, N );
	pod::Vector3f reflectDir = D - (N * (2.0f * dotProduct));
	limen::vector::normalize( reflectDir );

	pod::Vector3f bounceOrigin = firstHit.contact.point + (N * EPS);
	pod::Vector3f toListener = listenerPos - bounceOrigin;
	float distToListener = limen::vector::magnitude( toListener );

	pod::Ray secondaryRay;
	secondaryRay.origin = bounceOrigin;
	secondaryRay.direction = toListener / distToListener;

	pod::RayQuery secondHit = limen::physics::rayCast( secondaryRay, limen::physics::getWorld(), distToListener, pod::Collider::MASK_PHYSICAL );

	if ( secondHit.contact.penetration >= distToListener ) {
		result.valid = true;
		result.totalDistance = firstHit.contact.penetration + distToListener;
		result.retainedEnergy = reflectance;
		result.hitPoint = firstHit.contact.point;
	}

	return result;
}