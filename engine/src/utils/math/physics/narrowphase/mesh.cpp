#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

bool impl::meshAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, AABB );

	const auto& mesh = a;
	const auto& aabb = b;

	const auto& bvh  = *mesh.collider.mesh.bvh;
	const auto& meshData = *mesh.collider.mesh.mesh;

	// transform to local space for BVH query
	auto bounds = impl::transformAabbToLocal( aabb.bounds, impl::getTransform( mesh ) );
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( bvh, bounds, candidates );

	bool hit = false;
	// do collision per triangle
	for ( auto triID : candidates ) {
		size_t previousCount = manifold.points.size();
		auto tri = impl::fetchTriangle( meshData, triID, mesh ); // transform triangle to world space
		if ( !impl::triangleAabb( tri, aabb, manifold ) ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) manifold.points[i].featureA = triID;
	}
	return hit;
}
bool impl::meshObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, OBB );

	const auto& mesh = a;
	const auto& obb = b;

	const auto& bvh  = *mesh.collider.mesh.bvh;
	const auto& meshData = *mesh.collider.mesh.mesh;

	// transform to local space for BVH query
	auto bounds = impl::transformAabbToLocal( obb.bounds, impl::getTransform( mesh ) );
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( bvh, bounds, candidates );

	bool hit = false;
	// do collision per triangle
	for ( auto triID : candidates ) {
		size_t previousCount = manifold.points.size();
		auto tri = impl::fetchTriangle( meshData, triID, mesh ); // transform triangle to world space
		if ( !impl::triangleObb( tri, obb, manifold ) ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) manifold.points[i].featureA = triID;
	}
	return hit;
}
bool impl::meshSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, SPHERE );

	const auto& mesh = a;
	const auto& sphere = b;

	const auto& bvh  = *mesh.collider.mesh.bvh;
	const auto& meshData = *mesh.collider.mesh.mesh;

	// transform to local space for BVH query
	auto bounds = impl::transformAabbToLocal( sphere.bounds, impl::getTransform( mesh ) );		
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( bvh, bounds, candidates );

	bool hit = false;
	// do collision per triangle, each contact's being on its face (its normal the face's) or on an edge or corner of it
	const size_t first = manifold.points.size();
	STATIC_THREAD_LOCAL(limen::stl::vector<uint8_t>, onFace);
	onFace.clear();
	for ( auto triID : candidates ) {
		size_t previousCount = manifold.points.size();
		auto tri = impl::fetchTriangle( meshData, triID, mesh ); // transform triangle to world space
		if ( !impl::triangleSphere( tri, sphere, manifold ) ) continue;
		hit = true;
		const auto face = impl::triangleNormal( tri );
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) {
			manifold.points[i].featureA = triID;
			onFace.emplace_back( std::fabs( limen::vector::dot( manifold.points[i].normal, face ) ) > 0.9999f ? 1 : 0 ); // (however it is wound)
		}
	}
	// an edge or corner it meets where a face beside it is met too, facing within 30 degrees, is an edge inside a surface (two triangles of one floor):
	// its slanted normal is not the surface's, and would turn what rolls or bounces over the seam
	bool anyFace = false;
	for ( auto f : onFace ) anyFace |= f != 0;
	if ( anyFace ) {
		size_t kept = first;
		for ( size_t i = first; i < manifold.points.size(); ++i ) {
			bool inside = false;
			if ( !onFace[i - first] ) for ( size_t j = first; j < manifold.points.size() && !inside; ++j ) inside = onFace[j - first] && limen::vector::dot( manifold.points[i].normal, manifold.points[j].normal ) > 0.866f;
			if ( !inside ) manifold.points[kept++] = manifold.points[i];
		}
		manifold.points.resize( kept );
	}

	return hit;
}
// to-do
bool impl::meshPlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, PLANE );

	const auto& mesh = a;
	const auto& plane = b;

	const auto& bvh  = *mesh.collider.mesh.bvh;
	const auto& meshData = *mesh.collider.mesh.mesh;

	// transform to local space for BVH query
	auto bounds = impl::transformAabbToLocal( plane.bounds, impl::getTransform( mesh ) );		
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( bvh, bounds, candidates );

	bool hit = false;
	// do collision per triangle
	for ( auto triID : candidates ) {
		size_t previousCount = manifold.points.size();
		auto tri = impl::fetchTriangle( meshData, triID, mesh ); // transform triangle to world space
		if ( !impl::trianglePlane( tri, plane, manifold ) ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) manifold.points[i].featureA = triID;
	}

	return hit;
}
bool impl::meshCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, CAPSULE );

	const auto& mesh = a;
	const auto& capsule = b;

	const auto& bvh  = *mesh.collider.mesh.bvh;
	const auto& meshData = *mesh.collider.mesh.mesh;

	// transform to local space for BVH query
	auto bounds = impl::transformAabbToLocal( capsule.bounds, impl::getTransform( mesh ) );		
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( bvh, bounds, candidates );

	bool hit = false;
	// do collision per triangle
	for ( auto triID : candidates ) {
		size_t previousCount = manifold.points.size();
		auto tri = impl::fetchTriangle( meshData, triID, mesh ); // transform triangle to world space
		if ( !impl::triangleCapsule( tri, capsule, manifold ) ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) manifold.points[i].featureA = triID;
	}

	return hit;
}

bool impl::meshMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, MESH );

	const auto& bvhA = *a.collider.mesh.bvh;
	const auto& meshA = *a.collider.mesh.mesh;
	
	const auto& bvhB = *b.collider.mesh.bvh;
	const auto& meshB = *b.collider.mesh.mesh;

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	// compute overlaps between one BVH and another BVH
	STATIC_THREAD_LOCAL(pod::BVH::pairs_t, pairs);

	impl::queryOverlaps( bvhA, tA, bvhB, tB, pairs );

	bool hit = false;
	// do collision per triangle
	for (auto [idA, idB] : pairs ) {
		size_t previousCount = manifold.points.size();
		auto triA = impl::fetchTriangle( meshA, idA, a ); // transform triangles to world space
		auto triB = impl::fetchTriangle( meshB, idB, b );

		bool collides = impl::triangleTriangle( triA, triB, manifold );
		if ( !collides ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) {
			manifold.points[i].featureA = idA;
			manifold.points[i].featureB = idB;
		}
	}
	return hit;
}

// the mesh's triangles in the hull's bounds (a query of its tree), each with the hull's views near it; not the trees walked against each other through a transform
bool impl::meshHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( MESH, CONVEX_HULL );

	const auto& mesh = a;
	const auto& hull = b;
	const size_t pieces = hull.collider.convexHull.mesh->buffer_views.size();
	if ( pieces == 0 ) return false;

	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, triangles);
	impl::queryBVH( *mesh.collider.mesh.bvh, impl::transformAabbToLocal( hull.bounds, impl::getTransform( mesh ) ), triangles );
	if ( triangles.empty() ) return false;
	std::sort( triangles.begin(), triangles.end() );
	triangles.erase( std::unique( triangles.begin(), triangles.end() ), triangles.end() );

	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, views);
	bool hit = false;
	const size_t firstPoint = manifold.points.size();
	for ( auto triID : triangles ) {
		auto triView = impl::physicsBodyTriView( mesh, triID );
		if ( pieces == 1 ) { views.clear(); views.emplace_back( 0 ); }
		else impl::hullViewsNear( hull, impl::computeTriangleAABB( triView.collider.triangle ), views );
		for ( auto viewID : views ) {
			size_t previousCount = manifold.points.size();
			auto hullView = impl::physicsBodyHullView( hull, viewID );
			if ( !impl::triangleHull( triView, hullView, manifold ) ) continue;
			hit = true;
			for ( size_t i = previousCount; i < manifold.points.size(); ++i ) {
				manifold.points[i].featureA = triID;
				manifold.points[i].featureB = viewID;
			}
		}
	}
	if ( hit ) impl::reduceContacts( manifold.points, firstPoint );
	return hit;
}

void impl::drawMesh( const pod::PhysicsBody& body ) {
	const limen::Mesh* meshData = body.collider.mesh.mesh;
	auto transform = impl::getTransform( body );
	if ( !meshData ) return;
	// draw BVH instead
	if ( body.inverseMass == 0.0f ) {
		const auto& bvh = *body.collider.mesh.bvh;
		if ( !bvh.qBounds.empty() ) {
			for ( const auto& qBounds : bvh.qBounds ) limen::debug::drawShape( impl::dequantizeAABB( qBounds, bvh.rootBounds ), transform );
			return;
		}
		if ( !bvh.bounds.empty() ) {
			for ( const auto& bound : bvh.bounds ) limen::debug::drawShape( bound, transform );
			return;
		}
	}

	size_t totalTriangles = 0;
	for ( const auto& view : meshData->buffer_views ) totalTriangles += limen::mesh::triangleSlots( view );

	for ( size_t i = 0; i < totalTriangles; ++i ) {
		if ( !limen::mesh::isTriangle( *meshData, i ) ) continue;
		auto tri = limen::mesh::fetchTriangle( *meshData, i );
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
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const limen::Mesh& mesh, bool convex ) {
	if ( !body.collider.mesh.bvh ) {
		body.collider.mesh.bvh = new pod::BVH;
	} else {
		*body.collider.mesh.bvh = {};
	}
	limen::physics::initialize( body, mesh, *body.collider.mesh.bvh, convex );
	body.collider.mesh.ownsBvh = true;
	return body;
}

pod::PhysicsBody& limen::physics::initialize( pod::PhysicsBody& body, const limen::Mesh& mesh, pod::BVH& bvh, bool convex ) {
	body.collider.type = convex ? pod::ShapeType::CONVEX_HULL : pod::ShapeType::MESH;
	body.collider.mesh.mesh = &mesh;
	body.collider.mesh.bvh = &bvh;
	body.collider.mesh.ownsBvh = false;

	// to-do: move this to the above initialize to allow for deferred BVH building?
	if ( bvh.nodes.empty() && bvh.flatNodes.empty() ) {
		impl::buildMeshBVH( bvh, mesh, limen::physics::settings.meshBvhCapacity );
	}

	limen::physics::update( body );
	return body;
}