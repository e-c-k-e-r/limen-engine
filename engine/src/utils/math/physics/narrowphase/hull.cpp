#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

namespace impl {
	bool hullGeneric( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
		const auto& hull = a;
		const auto& body = b;

		STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, views);
		impl::hullViewsNear( hull, body.bounds, views );

		bool hit = false;
		const size_t firstPoint = manifold.points.size();
		for ( auto hullID : views ) {
			size_t previousCount = manifold.points.size();
			auto hullView = impl::physicsBodyHullView( hull, hullID );
			pod::Simplex simplex;
			if ( !impl::gjk( hullView, body, simplex ) ) continue;
			auto result = impl::epa( hullView, body, simplex );
			if ( !impl::generateClippingManifold( hullView, body, result, manifold ) ) continue;
			hit = true;
			for ( size_t i = previousCount; i < manifold.points.size(); ++i ) manifold.points[i].featureA = hullID;
		}
		if ( hit ) impl::reduceContacts( manifold.points, firstPoint );
		return hit;
	}
}

void impl::hullViewsNear( const pod::PhysicsBody& hull, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& views ) {
	views.clear();
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, candidates);
	impl::queryBVH( *hull.collider.convexHull.bvh, impl::transformAabbToLocal( bounds, impl::getTransform( hull ) ), candidates );
	for ( auto candidate : candidates ) {
		const auto viewID = pod::BVH::unpackID( candidate ).first;
		if ( std::find( views.begin(), views.end(), viewID ) == views.end() ) views.emplace_back( viewID );
	}
}

bool impl::hullAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, AABB );
	return hullGeneric(a, b, manifold );
}
bool impl::hullObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, OBB );
	return hullGeneric(a, b, manifold );
}
bool impl::hullSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, SPHERE );
	return hullGeneric(a, b, manifold );
}
bool impl::hullPlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, PLANE );
	return hullGeneric(a, b, manifold );
}
bool impl::hullCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, CAPSULE );
	return hullGeneric(a, b, manifold );
}
bool impl::hullMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, MESH );
	REVERSE_COLLIDER( a, b, impl::meshHull );
}
// each hull's views near the other (a query of each tree by the other's bounds, not the trees walked against each other through a transform), a pair of them collided once
bool impl::hullHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( CONVEX_HULL, CONVEX_HULL );
	if ( !impl::aabbOverlap( a.bounds, b.bounds ) ) return false; // (the broadphase's leaves are fat)
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, viewsA);
	STATIC_THREAD_LOCAL(limen::stl::vector<pod::BVH::index_t>, viewsB);
	impl::hullViewsNear( a, b.bounds, viewsA );
	if ( viewsA.empty() ) return false;
	impl::hullViewsNear( b, a.bounds, viewsB );

	bool hit = false;
	const size_t firstPoint = manifold.points.size();
	for ( auto viewIdA : viewsA ) for ( auto viewIdB : viewsB ) {
		size_t previousCount = manifold.points.size();
		auto viewA = impl::physicsBodyHullView( a, viewIdA );
		auto viewB = impl::physicsBodyHullView( b, viewIdB );

		pod::Simplex simplex;
		if ( !impl::gjk( viewA, viewB, simplex ) ) continue;

		auto result = impl::epa( viewA, viewB, simplex );
		if ( !impl::generateClippingManifold( viewA, viewB, result, manifold ) ) continue;
		hit = true;
		for ( size_t i = previousCount; i < manifold.points.size(); ++i ) {
			manifold.points[i].featureA = viewIdA;
			manifold.points[i].featureB = viewIdB;
		}
	}
	if ( hit ) impl::reduceContacts( manifold.points, firstPoint );
	return hit;
}

void impl::drawHull( const pod::PhysicsBody& body ) {
	const limen::Mesh* meshData = body.collider.convexHull.mesh;
	auto transform = impl::getTransform( body );
	if ( !meshData ) return;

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