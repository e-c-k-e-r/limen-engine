#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>

namespace {
	pod::AABB treeBounds( const pod::PhysicsBody& body ) {
		auto bounds = body.bounds;
		if ( body.inverseMass == 0.0f && !body.activity.kinematic ) return bounds;
		auto extent = bounds.max - bounds.min;
		float margin = limen::physics::settings.bvhUpdatePolicy.displacementThreshold * std::max( { extent.x, extent.y, extent.z } );
		bounds.min -= pod::Vector3f{ margin, margin, margin };
		bounds.max += pod::Vector3f{ margin, margin, margin };
		return bounds;
	}
	bool contains( const pod::AABB& outer, const pod::AABB& inner ) {
		return outer.min.x <= inner.min.x && outer.min.y <= inner.min.y && outer.min.z <= inner.min.z && outer.max.x >= inner.max.x && outer.max.y >= inner.max.y && outer.max.z >= inner.max.z;
	}
	// b's space into a's turned frame, b's scale kept (a box's box there is exact), and a's scale undone along a's own axes after it
	pod::Transform<> relativeOf( const pod::Transform<>& tA, const pod::Transform<>& tB ) {
		auto relative = limen::transform::relative( tA, tB );
		relative.scale = tB.scale;
		return relative;
	}
	pod::AABB inA( const pod::AABB& boundsB, const pod::Transform<>& relTransform, const pod::Vector3f& inverseScaleA ) {
		return impl::scaleAabb( impl::transformAabbToWorld( boundsB, relTransform ), inverseScaleA );
	}
}


pod::BVH::index_t impl::buildBVHNode( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds, pod::BVH::index_t start, pod::BVH::index_t end, pod::BVH::index_t capacity ) {
	pod::BVH::Node node{};
	node.left  = 0;
	node.right = 0;
	node.start = start;
	node.setCount(0);

	pod::AABB bound = bounds[bvh.indices[start]];
	for ( auto i = start + 1; i < end; ++i) bound = impl::mergeAabb( bound, bounds[bvh.indices[i]] );

	pod::BVH::index_t count = end - start;
	if ( count <= capacity ) {
		// leaf
		node.start = start;
		node.setCount(count);
		pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
		bvh.nodes.emplace_back(node);
		bvh.bounds.emplace_back(bound);
		return index;
	}

	// choose split axis by largest extent
	auto extent = bound.max - bound.min;
	auto axis = (extent.x > extent.y && extent.x > extent.z) ? 0 : (extent.y > extent.z ? 1 : 2);

	// sort indices by centroid along axis
	auto mid = ( start + end ) / 2;
	std::nth_element(bvh.indices.begin() + start, bvh.indices.begin() + mid, bvh.indices.begin() + end, [&](uint32_t a, uint32_t b) {
		return impl::aabbCenter(bounds[a])[axis] < impl::aabbCenter(bounds[b])[axis];
	});

	pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
	bvh.nodes.emplace_back( node ); // insert now, gets filled later
	bvh.bounds.emplace_back( bound );

	node.left = impl::buildBVHNode( bvh, bounds, start, mid, capacity );
	node.right = impl::buildBVHNode( bvh, bounds, mid, end, capacity );
	bvh.nodes[index] = node;
	return index;
}

pod::BVH::index_t impl::buildBVHNode_SAH( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds, pod::BVH::index_t start, pod::BVH::index_t end, pod::BVH::index_t capacity ) {
	struct Bin {
		pod::AABB bounds;
		pod::BVH::index_t count = 0;
	};

	pod::BVH::Node node{};
	node.left  = 0;
	node.right = 0;
	node.start = start;
	node.setCount(0);

	pod::AABB bound = bounds[bvh.indices[start]];
	for ( auto i = start + 1; i < end; ++i) bound = impl::mergeAabb( bound, bounds[bvh.indices[i]] );

	pod::BVH::index_t count = end - start;
	if ( count <= capacity ) {
		node.setCount(count);
		pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
		bvh.nodes.emplace_back(node);
		bvh.bounds.emplace_back(bound);
		return index;
	}

	constexpr auto numBins = 16;
	static thread_local Bin bins[numBins]; // do I even need to make this a static buffer......

	auto extent = bound.max - bound.min;
	auto bestAxis = -1, bestSplit = -1;
	float bestCost = std::numeric_limits<float>::infinity();

	for ( auto axis = 0; axis < 3; ++axis ) {
		if ( extent[axis] < EPS ) continue;
		for ( auto i = 0; i < numBins; i++ ) {
			bins[i].count = 0;
			bins[i].bounds = {};
		}

		float minC = bound.min[axis];
		float maxC = bound.max[axis];
		float scale = (float) numBins / (maxC - minC);

		for ( auto i = start; i < end; ++i ) {
			pod::BVH::index_t idx = bvh.indices[i];
			float c = impl::aabbCenter( bounds[idx] )[axis];
			pod::BVH::index_t binID = std::min((pod::BVH::index_t)(numBins - 1), (pod::BVH::index_t)((c - minC) * scale));
			bins[binID].bounds = bins[binID].count == 0 ? bounds[idx] : impl::mergeAabb( bins[binID].bounds, bounds[idx] );
			++bins[binID].count;
		}

		pod::AABB leftBounds[numBins], rightBounds[numBins];
		pod::BVH::index_t leftCount[numBins] = {}, rightCount[numBins] = {};

		pod::AABB acc;
		pod::BVH::index_t cnt = 0;
		for ( auto i = 0; i < numBins; i++ ) {
			if ( bins[i].count > 0 ) acc = (cnt == 0) ? bins[i].bounds : impl::mergeAabb( acc, bins[i].bounds );
			cnt += bins[i].count;
			leftBounds[i] = acc;
			leftCount[i] = cnt;
		}


		acc = {};
		cnt = 0;
		for ( auto i = numBins - 1; i >= 0; i-- ) {
			if ( bins[i].count > 0 ) acc = (cnt == 0) ? bins[i].bounds : impl::mergeAabb( acc, bins[i].bounds );
			cnt += bins[i].count;
			rightBounds[i] = acc;
			rightCount[i] = cnt;
		}

		// precompute area
		float leftArea[numBins], rightArea[numBins];
		for ( auto i = 0; i < numBins; i++ ) leftArea[i] = impl::aabbSurfaceArea( leftBounds[i] );
		for ( auto i = 0; i < numBins; i++ ) rightArea[i] = impl::aabbSurfaceArea( rightBounds[i] );
		
		float parentArea = impl::aabbSurfaceArea(bound);

		for ( auto i = 0; i < numBins - 1; i++ ) {
			if ( leftCount[i] == 0 || rightCount[i + 1] == 0 ) continue;
			float cost = 1.0f + (
				( leftArea[i] / parentArea ) * leftCount[i] +
				( rightArea[i + 1] / parentArea ) * rightCount[i + 1]
			);
			if ( cost < bestCost ) {
				bestCost = cost;
				bestAxis = axis;
				bestSplit = i;
			}
		}
	}

	// fallback: no valid split → make leaf
	if ( bestAxis == -1 ) {
		node.setCount(count); // node.count = count;
		pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
		bvh.nodes.emplace_back(node);
		bvh.bounds.emplace_back(bound);
		return index;
	}

	float minC = bound.min[bestAxis];
	float maxC = bound.max[bestAxis];
	float scale = (float) numBins / (maxC - minC);

	auto midIt = std::partition( bvh.indices.begin() + start, bvh.indices.begin() + end, [&](pod::BVH::index_t idx) {
		float c = impl::aabbCenter( bounds[idx] )[bestAxis ];
		pod::BVH::index_t binID = std::min((pod::BVH::index_t)(numBins - 1), (pod::BVH::index_t)((c - minC) * scale));
		return binID <= bestSplit;
	});

	pod::BVH::index_t mid = (pod::BVH::index_t) ( midIt - bvh.indices.begin() );

	// if partition failed (all left or all right), force leaf
	if ( mid == start || mid == end ) {
		node.setCount(count); // node.count = count;
		pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
		bvh.nodes.emplace_back(node);
		bvh.bounds.emplace_back(bound);
		return index;
	}

	pod::BVH::index_t index = (pod::BVH::index_t) bvh.nodes.size();
	bvh.nodes.emplace_back(node);
	bvh.bounds.emplace_back(bound);

	node.left  = impl::buildBVHNode_SAH( bvh, bounds, start, mid, capacity );
	node.right = impl::buildBVHNode_SAH( bvh, bounds, mid, end, capacity );
	bvh.nodes[index] = node;
	return index;
}

void impl::buildBroadphaseBVH( pod::BVH& bvh, const limen::stl::vector<pod::PhysicsBody*>& bodies, pod::BVH::index_t capacity, bool filters, bool filterType ) {
	if ( bodies.empty() ) return;

	bvh.indices.clear();
	bvh.nodes.clear();
	bvh.bounds.clear();
	bvh.bounds.reserve(bodies.size());
	bvh.indices.reserve(bodies.size());

	// stores bounds
	limen::stl::vector<pod::AABB> bounds(bodies.size(), { {FLT_MAX, FLT_MAX, FLT_MAX}, {-FLT_MAX, -FLT_MAX, -FLT_MAX} });

	// populate initial indices and bounds
	for ( auto i = 0; i < bodies.size(); ++i ) {
		if ( filters && ( bodies[i]->inverseMass == 0.0f && !bodies[i]->activity.kinematic ) != filterType ) continue;

		bounds[i] = ::treeBounds( *bodies[i] );
		bvh.indices.emplace_back(i);
	}

	if ( bvh.indices.empty() ) return; // inserted nothing

	// recursively build BVH from indices
	if ( limen::physics::settings.useBvhSahBodies ) impl::buildBVHNode_SAH( bvh, bounds, 0, bvh.indices.size(), capacity );
	else impl::buildBVHNode( bvh, bounds, 0, bvh.indices.size(), capacity );
	// set root bounds
	bvh.rootBounds = bvh.bounds[0];
	// flatten if requested
	if ( limen::physics::settings.flattenBvhBodies ) {
		impl::flattenBVH( bvh, 0 );
		bvh.nodes.clear();
		bvh.bounds.clear();
	}

	// mark as clean
	bvh.dirty = false;
}

void impl::buildMeshBVH( pod::BVH& bvh, const limen::Mesh& mesh, pod::BVH::index_t capacity ) {
	uint32_t triangles = mesh.index.count / 3;

	bvh.indices.clear();
	bvh.nodes.clear();
	bvh.bounds.clear();
	bvh.bounds.reserve( triangles );
	bvh.indices.reserve( triangles );

	limen::stl::vector<pod::AABB> bounds;
	bounds.reserve( triangles );

	limen::stl::vector<uint32_t> packed;
	packed.reserve( triangles );

	const auto& views = mesh.buffer_views;

	// (a view with no indices or no positions, as a glTF's primitive may be: no triangles of it; a mesh of none: an empty BVH, nothing to collide)
	uint32_t triID = 0;
	uint32_t viewID = 0;
	for ( auto& view : views ) {
		if ( !view.has( "index" ) || !view.has( "position" ) ) {
			LIMEN_MSG_WARNING( "BVH: a mesh's view {} has no {}: no triangles of it", viewID, view.has( "index" ) ? "positions" : "indices" );
			viewID++;
			continue;
		}
		auto& indices   = view["index"];
		auto& positions = view["position"];

		auto tris = limen::mesh::triangleSlots( view );

		for ( auto triIndexID = 0; triIndexID < tris; ++triIndexID ) {
			if ( !limen::mesh::isTriangle( view, indices, triIndexID ) ) continue; // (a strip's place that is not one)
			auto tri = limen::mesh::fetchTriangle( view, indices, positions, triIndexID );
			auto aabb = impl::computeTriangleAABB( tri );
			bounds.emplace_back( aabb );
			packed.emplace_back( pod::BVH::packID(viewID, triIndexID) );
			bvh.indices.emplace_back( triID++ );
		}
		viewID++;
	}

	if ( bounds.empty() ) { bvh.dirty = false; return; }

	// recursively build BVH from indices
	if ( limen::physics::settings.useBvhSahMeshes ) impl::buildBVHNode_SAH( bvh, bounds, 0, bvh.indices.size(), capacity );
	else impl::buildBVHNode( bvh, bounds, 0, bvh.indices.size(), capacity );
	// set root bounds
	bvh.rootBounds = bvh.bounds[0];
	// flatten if requested
	if ( limen::physics::settings.flattenBvhMeshes ) {
		impl::flattenBVH( bvh, 0 );
		bvh.nodes.clear();
		bvh.bounds.clear();
	}
	// update packed IDs
	for ( size_t i = 0; i < bvh.indices.size(); ++i ) bvh.indices[i] = packed[bvh.indices[i]];
	// mark as clean
	bvh.dirty = false;
}

void impl::buildConvexHullBVH( pod::BVH& bvh, const limen::Mesh& mesh, pod::BVH::index_t capacity ) {
	const auto& views = mesh.buffer_views;

	uint32_t hullCount = views.size();

	bvh.indices.clear();
	bvh.nodes.clear();
	bvh.bounds.clear();
	if ( views.empty() ) { bvh.dirty = false; return; } // (no hulls: nothing to collide)
	bvh.bounds.reserve( hullCount );
	bvh.indices.reserve( hullCount );

	// stores bounds
	limen::stl::vector<pod::AABB> bounds;
	bounds.reserve( hullCount );

	// populate initial indices and bounds
	for ( size_t viewID = 0; viewID < hullCount; ++viewID ) {
		const auto& view = views[viewID];
		auto aabb = impl::computeConvexHullAABB( view );

		bounds.emplace_back( aabb );
		bvh.indices.emplace_back( viewID );
	}

	LIMEN_ASSERT( !bounds.empty() );

	// recursively build BVH from indices
	if ( limen::physics::settings.useBvhSahMeshes ) impl::buildBVHNode_SAH( bvh, bounds, 0, bvh.indices.size(), capacity );
	else impl::buildBVHNode( bvh, bounds, 0, bvh.indices.size(), capacity );
	bvh.rootBounds = bvh.bounds[0];
	// flatten if requested
	if ( limen::physics::settings.flattenBvhMeshes ) {
		impl::flattenBVH( bvh, 0 );
		bvh.nodes.clear();
		bvh.bounds.clear();
	}

	// mark as clean
	bvh.dirty = false;
}

pod::BVH::UpdatePolicy::Decision impl::decideBVHUpdate( pod::BVH& bvh, limen::stl::vector<pod::PhysicsBody*>& bodies, const pod::BVH::UpdatePolicy& policy, size_t frameCounter ) {
	// BVH is not built
	if ( bvh.indices.empty() || (bvh.nodes.empty() && bvh.flatNodes.empty()) ) {
		return pod::BVH::UpdatePolicy::Decision::REBUILD;
	}
	if ( bodies.empty() ) {
		return pod::BVH::UpdatePolicy::Decision::NONE;
	}
	// a dirty BVH has indices of other bodies (a removal moves every one after), so it isn't looked at, it is rebuilt
	if ( bvh.dirty ) return pod::BVH::UpdatePolicy::Decision::REBUILD;

	uint32_t dirtyCount = 0;
	float oldRootArea = impl::aabbSurfaceArea( bvh.rootBounds );

	// update/check each body
	if ( !bvh.flatNodes.empty() ) {
		pod::Vector3f scale = impl::computeDequantizeScale( bvh.rootBounds );
		for ( auto i = 0; i < bvh.flatNodes.size(); ++i ) {
			auto& node = bvh.flatNodes[i];
			if ( node.getCount() == 0 ) continue;

			pod::AABB newLeafBounds = bodies[bvh.indices[node.start]]->bounds;
			for ( pod::BVH::index_t j = 1; j < node.getCount(); ++j ) {
				newLeafBounds = impl::mergeAabb(newLeafBounds, bodies[bvh.indices[node.start + j]]->bounds);
			}

			pod::AABB oldBounds = impl::dequantizeAABB( bvh.qBounds[i], bvh.rootBounds, scale );

			if ( !::contains( oldBounds, newLeafBounds ) ) dirtyCount += node.getCount();
		}
	} else {
		for ( auto i = 0; i < bvh.nodes.size(); ++i ) {
			auto& node = bvh.nodes[i];
			if ( /*node.count*/ node.getCount() == 0 ) continue;
			auto& body = *bodies[bvh.indices[node.start]];

			auto& oldBounds = bvh.bounds[i];
			auto& newBounds = body.bounds;

			if ( !::contains( oldBounds, newBounds ) ) ++dirtyCount;
		}
	}

	float dirtyRatio = (float) dirtyCount / (float) bvh.indices.size();

	// compute new root bounds
	pod::AABB newRoot = ::treeBounds( *bodies[bvh.indices[0]] );
	for ( auto i = 1; i < bvh.indices.size(); ++i ) newRoot = impl::mergeAabb(newRoot, ::treeBounds( *bodies[bvh.indices[i]] ));

	float newRootArea = impl::aabbSurfaceArea( newRoot );
	// BVH is too out of date, rebuild it
	if ( bvh.dirty || dirtyRatio > policy.dirtyRatioThreshold || newRootArea > oldRootArea * policy.overlapThreshold || frameCounter % policy.maxFramesBeforeRebuild == 0 ) {
		return pod::BVH::UpdatePolicy::Decision::REBUILD;
	}

	if ( dirtyCount > 0 ) {
		return pod::BVH::UpdatePolicy::Decision::REFIT;
	}
	return pod::BVH::UpdatePolicy::Decision::NONE;
}

void impl::refitBVH( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds ) {
	if ( bvh.nodes.empty() && bvh.flatNodes.empty() ) return;

	pod::AABB newRoot = bounds[bvh.indices[0]];
	for ( auto i = 1; i < bvh.indices.size(); ++i ) {
		newRoot = impl::mergeAabb(newRoot, bounds[bvh.indices[i]]);
	}
	bvh.rootBounds = newRoot;

	if ( !bvh.flatNodes.empty() ) {
		pod::Vector3f invScale = impl::computeQuantizeScale(bvh.rootBounds);

		for ( int64_t i = (int64_t) bvh.flatNodes.size() - 1; i >= 0; i-- ) {
			auto& node = bvh.flatNodes[i];
			auto& qbound = bvh.qBounds[i];

			if ( node.getCount() > 0 ) {
				pod::AABB floatBound = bounds[bvh.indices[node.start]];
				for ( auto j = 1; j < node.getCount(); j++ ) {
					floatBound = impl::mergeAabb( floatBound, bounds[bvh.indices[node.start + j]] );
				}
				qbound = impl::quantizeAABB(floatBound, bvh.rootBounds, invScale);
			} else {
				pod::BVH::index_t left = i + 1;
				pod::BVH::index_t right = bvh.flatNodes[left].getSkipIndex(left);

				qbound = impl::mergeAabb( bvh.qBounds[left], bvh.qBounds[right] );
			}
		}
	} else {
		limen::stl::vector<pod::BVH::index_t> leaves;
		leaves.reserve(limen::physics::settings.reserveCount);
		for ( auto i = 0; i < bvh.nodes.size(); i++ ) {
			if ( bvh.nodes[i].getCount() > 0 ) leaves.emplace_back(i);
		}

		for ( auto i = 0; i < leaves.size(); i++ ) {
			auto nodeID = leaves[i];
			auto& node = bvh.nodes[nodeID];
			auto& bound = bvh.bounds[nodeID];
			bound = bounds[bvh.indices[node.start]];
			for ( auto j = 1; j < node.getCount(); j++ )
				bound = impl::mergeAabb(bound, bounds[bvh.indices[node.start + j]]);
		}

		for ( int64_t i = (int64_t) bvh.nodes.size() - 1; i >= 0; i-- ) {
			auto& node = bvh.nodes[i];
			auto& bound = bvh.bounds[i];
			if ( node.getCount() == 0 ) {
				bound = impl::mergeAabb(bvh.bounds[node.left], bvh.bounds[node.right]);
			}
		}

		bvh.rootBounds = bvh.bounds[0];
	}
}

// avoids creating a vector for bounds
void impl::refitBVH( pod::BVH& bvh, const limen::stl::vector<pod::PhysicsBody*>& bodies ) {
	if ( bvh.nodes.empty() && bvh.flatNodes.empty() ) return;

	pod::AABB newRoot = ::treeBounds( *bodies[bvh.indices[0]] );
	for ( auto i = 1; i < bvh.indices.size(); ++i ) {
		newRoot = impl::mergeAabb(newRoot, ::treeBounds( *bodies[bvh.indices[i]] ));
	}
	bvh.rootBounds = newRoot;

	if ( !bvh.flatNodes.empty() ) {
		pod::Vector3f invScale = impl::computeQuantizeScale(bvh.rootBounds);

		for ( int64_t i = (int64_t) bvh.flatNodes.size() - 1; i >= 0; i-- ) {
			auto& node = bvh.flatNodes[i];
			auto& qbound = bvh.qBounds[i];

			if ( node.getCount() > 0 ) {
				auto nodeID = bvh.indices[node.start];
				pod::AABB floatBound = ::treeBounds( *bodies[nodeID] );
				node.setAsleep(!bodies[nodeID]->activity.awake);

				for ( auto j = 1; j < node.getCount(); j++ ) {
					auto bodyID = bvh.indices[node.start + j];
					floatBound = impl::mergeAabb( floatBound, ::treeBounds( *bodies[bodyID] ) );
					node.setAsleep(node.isAsleep() && !bodies[bodyID]->activity.awake);
				}
				qbound = impl::quantizeAABB(floatBound, bvh.rootBounds, invScale);
			} else {
				pod::BVH::index_t left = i + 1;
				pod::BVH::index_t right = bvh.flatNodes[left].getSkipIndex(left);
				qbound = impl::mergeAabb( bvh.qBounds[left], bvh.qBounds[right] );
				node.setAsleep( bvh.flatNodes[left].isAsleep() && bvh.flatNodes[right].isAsleep() );
			}
		}
	} else {
		for ( auto i = 0; i < bvh.nodes.size(); i++ ) {
			auto& node = bvh.nodes[i];
			if ( node.getCount() == 0 ) continue;

			auto& bound = bvh.bounds[i];
			auto nodeID = bvh.indices[node.start];
			bound = ::treeBounds( *bodies[nodeID] );
			node.setAsleep(!bodies[nodeID]->activity.awake);

			for ( auto j = 1; j < node.getCount(); j++ ) {
				auto bodyID = bvh.indices[node.start + j];
				bound = impl::mergeAabb( bound, ::treeBounds( *bodies[bodyID] ) );
				node.setAsleep(node.isAsleep() && !bodies[bodyID]->activity.awake);
			}
		}

		for ( int64_t i = (int64_t) bvh.nodes.size() - 1; i >= 0; i-- ) {
			auto& node = bvh.nodes[i];
			if ( node.getCount() > 0 ) continue;

			bvh.bounds[i] = impl::mergeAabb( bvh.bounds[node.left], bvh.bounds[node.right] );
			node.setAsleep( bvh.nodes[node.left].isAsleep() && bvh.nodes[node.right].isAsleep());
		}

		bvh.rootBounds = bvh.bounds[0];
	}
}

void impl::refitBVH( pod::BVH& bvh, const limen::Mesh& mesh ) {
	uint32_t triangles = mesh.index.count / 3;

	limen::stl::vector<pod::AABB> bounds;
	bounds.reserve( triangles );

	const auto& views = mesh.buffer_views;
	LIMEN_ASSERT( !views.empty() );

	// populate initial indices and bounds
	for ( auto& view : views ) {
		auto& indices   = view["index"];
		auto& positions = view["position"];

		auto tris = limen::mesh::triangleSlots( view );
		for ( auto triIndexID = 0; triIndexID < tris; ++triIndexID ) {
			if ( !limen::mesh::isTriangle( view, indices, triIndexID ) ) continue; // (as the build skipped it)
			auto tri = limen::mesh::fetchTriangle( view, indices, positions, triIndexID );
			auto aabb = impl::computeTriangleAABB( tri );
			bounds.emplace_back(aabb);
		}
	}
	
	// recursively build BVH from indices
	impl::refitBVH( bvh, bounds );
}

pod::BVH::index_t impl::flattenBVH( pod::BVH& bvh, pod::BVH::index_t nodeID ) {
	if ( nodeID == 0 ) {
		bvh.flatNodes.clear();
		bvh.qBounds.clear();

		bvh.flatNodes.reserve(bvh.nodes.size());
		bvh.qBounds.reserve(bvh.bounds.size());
	}

	const auto& node = bvh.nodes[nodeID];
	pod::BVH::index_t flatID = (pod::BVH::index_t) bvh.flatNodes.size();
	bvh.flatNodes.emplace_back(); // placeholder
	
	pod::Vector3f invScale = impl::computeQuantizeScale( bvh.rootBounds );
	bvh.qBounds.emplace_back( impl::quantizeAABB( bvh.bounds[nodeID], bvh.rootBounds, invScale ) );

	pod::BVH::FlatNode flat{};
	flat.setCount(node.getCount());
	flat.setAsleep(node.isAsleep());

	// leaf
	if ( node.getCount() > 0 ) {
		flat.start = node.start;
		bvh.flatNodes[flatID] = flat;
		return flatID + 1;
	}
	// internal
	else {
		pod::BVH::index_t leftID  = impl::flattenBVH( bvh, node.left );
		pod::BVH::index_t rightID = impl::flattenBVH( bvh, node.right );

		flat.skipIndex = rightID;
		bvh.flatNodes[flatID] = flat;
		return rightID;
	}
}

// collects a list of nodes that are overlapping with each other
void impl::traverseNodePair(const pod::BVH& bvh, pod::BVH::index_t nodeAID, pod::BVH::index_t nodeBID, pod::BVH::pairs_t& pairs) {
	const auto& nodeA = bvh.nodes[nodeAID];
	const auto& nodeB = bvh.nodes[nodeBID];

	if ( nodeA.isAsleep() && nodeB.isAsleep() ) return;
	if ( !impl::aabbOverlap( bvh.bounds[nodeAID], bvh.bounds[nodeBID] ) ) return;

	if ( nodeA.getCount() > 0 && nodeB.getCount() > 0 ) {
		for ( auto i = 0; i < nodeA.getCount(); ++i ) {
			for ( auto j = 0; j < nodeB.getCount(); ++j ) {
				pod::BVH::index_t bodyA = bvh.indices[nodeA.start + i];
				pod::BVH::index_t bodyB = bvh.indices[nodeB.start + j];
				if ( bodyA == bodyB ) continue;
				if ( bodyA > bodyB ) std::swap( bodyA, bodyB );

				pairs.emplace_back(bodyA, bodyB);
			}
		}
		return;
	}

	if ( nodeA.getCount() == 0 ) {
		impl::traverseNodePair( bvh, nodeA.left, nodeBID, pairs );
		impl::traverseNodePair( bvh, nodeA.right, nodeBID, pairs );
	} else if ( nodeB.getCount() == 0 ) {
		impl::traverseNodePair( bvh, nodeAID, nodeB.left, pairs );
		impl::traverseNodePair( bvh, nodeAID, nodeB.right, pairs );
	}
}
// collects a list of nodes from each BVH that are overlapping with each other (for mesh v mesh)
void impl::traverseNodePair( const pod::BVH& bvhA, pod::BVH::index_t nodeAID, const pod::BVH& bvhB, pod::BVH::index_t nodeBID, pod::BVH::pairs_t& pairs ) {
	const auto& nodeA = bvhA.nodes[nodeAID];
	const auto& nodeB = bvhB.nodes[nodeBID];

	if ( nodeA.isAsleep() && nodeB.isAsleep() ) return;
	if ( !impl::aabbOverlap( bvhA.bounds[nodeAID], bvhB.bounds[nodeBID] ) ) return;

	if ( nodeA.getCount() > 0 && nodeB.getCount() > 0 ) {
		for ( auto i = 0; i < nodeA.getCount(); ++i ) {
			for ( auto j = 0; j < nodeB.getCount(); ++j ) {
				pod::BVH::index_t bodyA = bvhA.indices[nodeA.start + i];
				pod::BVH::index_t bodyB = bvhB.indices[nodeB.start + j];
				if ( bodyA == bodyB ) continue;
				//if ( bodyA > bodyB ) std::swap( bodyA, bodyB );

				pairs.emplace_back(bodyA, bodyB);
			}
		}
		return;
	}

	if ( nodeA.getCount() == 0 && nodeB.getCount() == 0 ) {
		if ( impl::aabbSurfaceArea(bvhA.bounds[nodeAID]) > impl::aabbSurfaceArea(bvhB.bounds[nodeBID]) ) {
			impl::traverseNodePair( bvhA, nodeA.left, bvhB, nodeBID, pairs );
			impl::traverseNodePair( bvhA, nodeA.right, bvhB, nodeBID, pairs );
		} else {
			impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.left, pairs );
			impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.right, pairs );
		}
	}
	else if ( nodeA.getCount() == 0 ) {
		impl::traverseNodePair( bvhA, nodeA.left, bvhB, nodeBID, pairs );
		impl::traverseNodePair( bvhA, nodeA.right, bvhB, nodeBID, pairs );
	}
	else if ( nodeB.getCount() == 0 ) {
		impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.left, pairs );
		impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.right, pairs );
	}
}

void impl::traverseNodePair( const pod::BVH& bvhA, pod::BVH::index_t nodeAID, const pod::BVH& bvhB, pod::BVH::index_t nodeBID, const pod::Transform<>& relTransform, const pod::Vector3f& inverseScaleA, pod::BVH::pairs_t& pairs ) {
	const auto& nodeA = bvhA.nodes[nodeAID];
	const auto& nodeB = bvhB.nodes[nodeBID];

	if ( nodeA.isAsleep() && nodeB.isAsleep() ) return;

	pod::AABB boundsB_in_A = ::inA( bvhB.bounds[nodeBID], relTransform, inverseScaleA );
	if ( !impl::aabbOverlap( bvhA.bounds[nodeAID], boundsB_in_A ) ) return;

	if ( nodeA.getCount() > 0 && nodeB.getCount() > 0 ) {
		for ( auto i = 0; i < nodeA.getCount(); ++i ) {
			for ( auto j = 0; j < nodeB.getCount(); ++j ) {
				pairs.emplace_back(bvhA.indices[nodeA.start + i], bvhB.indices[nodeB.start + j]);
			}
		}
		return;
	}

	if ( nodeA.getCount() == 0 && nodeB.getCount() == 0 ) {
		if ( impl::aabbSurfaceArea(bvhA.bounds[nodeAID]) > impl::aabbSurfaceArea(boundsB_in_A) ) {
			impl::traverseNodePair( bvhA, nodeA.left, bvhB, nodeBID, relTransform, inverseScaleA, pairs );
			impl::traverseNodePair( bvhA, nodeA.right, bvhB, nodeBID, relTransform, inverseScaleA, pairs );
		} else {
			impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.left, relTransform, inverseScaleA, pairs );
			impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.right, relTransform, inverseScaleA, pairs );
		}
	}
	else if ( nodeA.getCount() == 0 ) {
		impl::traverseNodePair( bvhA, nodeA.left, bvhB, nodeBID, relTransform, inverseScaleA, pairs );
		impl::traverseNodePair( bvhA, nodeA.right, bvhB, nodeBID, relTransform, inverseScaleA, pairs );
	}
	else if ( nodeB.getCount() == 0 ) {
		impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.left, relTransform, inverseScaleA, pairs );
		impl::traverseNodePair( bvhA, nodeAID, bvhB, nodeB.right, relTransform, inverseScaleA, pairs );
	}
}

void impl::traverseBVH( const pod::BVH& bvh, pod::BVH::index_t nodeID, pod::BVH::pairs_t& pairs ) {
	const auto& node = bvh.nodes[nodeID];

	if ( node.getCount() > 0 ) {
		for ( auto i = 0; i < node.getCount(); ++i ) {
			for ( auto j = i + 1; j < node.getCount(); ++j ) {
				pod::BVH::index_t bodyA = bvh.indices[node.start + i];
				pod::BVH::index_t bodyB = bvh.indices[node.start + j];

				if ( bodyA == bodyB ) continue;
				if ( bodyA > bodyB ) std::swap( bodyA, bodyB );

				pairs.emplace_back(bodyA, bodyB);
			}
		}
		return;
	}

	impl::traverseNodePair( bvh, node.left, node.right, pairs );

	impl::traverseBVH( bvh, node.left, pairs );
	impl::traverseBVH( bvh, node.right, pairs );
}

void impl::queryOverlaps( const pod::BVH& bvh, pod::BVH::pairs_t& outPairs ) {
	if ( !bvh.flatNodes.empty() ) return impl::queryFlatOverlaps( bvh, outPairs );

	if ( bvh.nodes.empty() ) return;
	outPairs.reserve(limen::physics::settings.reserveCount);
	impl::traverseBVH( bvh, 0, outPairs );

	impl::postprocessPairs( outPairs );
}

void impl::queryOverlaps( const pod::BVH& bvhA, const pod::BVH& bvhB, pod::BVH::pairs_t& outPairs ) {
	if ( !bvhA.flatNodes.empty() && !bvhB.flatNodes.empty() ) return impl::queryFlatOverlaps( bvhA, bvhB, outPairs );

	if ( bvhA.nodes.empty() || bvhB.nodes.empty() ) return;
	outPairs.reserve(limen::physics::settings.reserveCount);
	impl::traverseNodePair(bvhA, 0, bvhB, 0, outPairs);

	impl::postprocessPairs( outPairs );
}

void impl::queryOverlaps( const pod::BVH& bvhA, const pod::Transform<>& tA, const pod::BVH& bvhB, const pod::Transform<>& tB, pod::BVH::pairs_t& outPairs ) {
	if ( !bvhA.flatNodes.empty() && !bvhB.flatNodes.empty() ) return impl::queryFlatOverlaps( bvhA, tA, bvhB, tB, outPairs );

	if ( bvhA.nodes.empty() || bvhB.nodes.empty() ) return;
	outPairs.reserve(limen::physics::settings.reserveCount);
	impl::traverseNodePair(bvhA, 0, bvhB, 0, ::relativeOf( tA, tB ), limen::vector::divide( 1.0f, tA.scale ), outPairs);

	impl::postprocessPairs( outPairs );
}

// query a BVH with an AABB via a stack
void impl::queryBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices ) {
	if ( !bvh.flatNodes.empty() ) return impl::queryFlatBVH( bvh, bounds, outIndices );

	if ( bvh.nodes.empty() ) return;
	outIndices.reserve(limen::physics::settings.reserveCount);

	static thread_local limen::stl::stack<pod::BVH::index_t> stack;
	//stack.clear(); // there is no stack.clear(), and the stack should already be cleared by the end of this function
	stack.push(0);

	while ( !stack.empty() ) {
		pod::BVH::index_t idx = stack.top(); stack.pop();
		auto& node = bvh.nodes[idx];
		if ( node.isAsleep() ) continue;
		if ( !impl::aabbOverlap( bounds, bvh.bounds[idx] ) ) continue;

		if ( node.getCount() > 0 ) {
			for ( auto i = 0; i < node.getCount(); ++i) outIndices.emplace_back(bvh.indices[node.start + i]);
		} else {
			stack.push(node.left);
			stack.push(node.right);
		}
	}
}
namespace {
	// (built before a body was taken away: every one after it moved down a place, the last past the end; one made since is after its indices, not
	// met until the step builds it again, as one moved is met where it was)
	bool stale( const limen::physics::World& world ) { return world.dynamicBvh.removed != world.bodiesRemoved || ( limen::physics::settings.useSplitBvhs && world.staticBvh.removed != world.bodiesRemoved ); }
}
void impl::queryWorld( const limen::physics::World& world, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist ) {
	if ( ::stale( world ) ) {
		for ( size_t i = 0; i < world.bodies.size(); ++i ) {
			float tMin = 0.0f, tMax = 0.0f;
			if ( impl::rayAabbIntersect( ray, ::treeBounds( *world.bodies[i] ), tMin, tMax ) && tMin <= maxDist ) outIndices.emplace_back( (pod::BVH::index_t) i );
		}
		return;
	}
	impl::queryBVH( world.dynamicBvh, ray, outIndices, maxDist );
	if ( limen::physics::settings.useSplitBvhs ) impl::queryBVH( world.staticBvh, ray, outIndices, maxDist );
}
void impl::queryWorldPlace( const limen::physics::World& world, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices ) {
	if ( ::stale( world ) ) {
		for ( size_t i = 0; i < world.bodies.size(); ++i ) if ( impl::aabbOverlap( bounds, ::treeBounds( *world.bodies[i] ) ) ) outIndices.emplace_back( (pod::BVH::index_t) i );
		return;
	}
	impl::queryBVHPlace( world.dynamicBvh, bounds, outIndices );
	if ( limen::physics::settings.useSplitBvhs ) impl::queryBVHPlace( world.staticBvh, bounds, outIndices );
}
void impl::queryBVHPlace( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices ) {
	if ( !bvh.flatNodes.empty() ) {
		const auto& nodes = bvh.flatNodes;
		if ( !impl::aabbOverlap( bounds, bvh.rootBounds ) ) return;
		const pod::qAABB query = impl::quantizeAABB( bounds, bvh.rootBounds, impl::computeQuantizeScale( bvh.rootBounds ) );
		pod::BVH::index_t idx = 0;
		while ( idx < nodes.size() ) {
			const auto& node = nodes[idx];
			if ( node.isUnloaded() || !impl::aabbOverlap( query, bvh.qBounds[idx] ) ) { idx = node.getSkipIndex( idx ); continue; }
			for ( auto i = 0; i < node.getCount(); ++i ) outIndices.emplace_back( bvh.indices[node.start + i] );
			++idx;
		}
		return;
	}
	if ( bvh.nodes.empty() ) return;
	static thread_local limen::stl::vector<pod::BVH::index_t> stack;
	stack.clear();
	stack.emplace_back( 0 );
	while ( !stack.empty() ) {
		const auto idx = stack.back(); stack.pop_back();
		const auto& node = bvh.nodes[idx];
		if ( !impl::aabbOverlap( bounds, bvh.bounds[idx] ) ) continue;
		if ( node.getCount() > 0 ) for ( auto i = 0; i < node.getCount(); ++i ) outIndices.emplace_back( bvh.indices[node.start + i] );
		else { stack.emplace_back( node.left ); stack.emplace_back( node.right ); }
	}
}
void impl::queryBVH( const pod::BVH& bvh, const pod::PhysicsBody& body, limen::stl::vector<pod::BVH::index_t>& outIndices ) {
	return impl::queryBVH( bvh, body.bounds, outIndices );
}

// query a BVH with an AABB via recursion
void impl::queryBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices, pod::BVH::index_t nodeID ) {
	if ( !bvh.flatNodes.empty() ) return impl::queryFlatBVH( bvh, bounds, outIndices );

	if ( nodeID == 0 ) outIndices.reserve(limen::physics::settings.reserveCount);

	const auto& node = bvh.nodes[nodeID];
	if ( node.isAsleep() ) return;
	if ( !impl::aabbOverlap( bounds, bvh.bounds[nodeID] ) ) return;

	if ( node.getCount() > 0 ) {
		for ( auto i = 0; i < node.getCount(); ++i ) outIndices.emplace_back(bvh.indices[node.start + i]);
		return;
	}

	// recurse
	impl::queryBVH( bvh, bounds, outIndices, node.left );
	impl::queryBVH( bvh, bounds, outIndices, node.right );
}

// query a BVH with a ray via a stack
void impl::queryBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist ) {
	if ( !bvh.flatNodes.empty() ) return impl::queryFlatBVH( bvh, ray, outIndices, maxDist );

	if ( bvh.nodes.empty() ) return;
	outIndices.reserve(limen::physics::settings.reserveCount);

	static thread_local limen::stl::stack<pod::BVH::index_t> stack;
	//stack.clear(); // there is no stack.clear(), and the stack should already be cleared by the end of this function
	stack.push(0);

	while ( !stack.empty() ) {
		pod::BVH::index_t idx = stack.top(); stack.pop();
		const auto& node = bvh.nodes[idx];

		float tMin, tMax;
		//if ( node.isAsleep() ) continue;
		if ( !impl::rayAabbIntersect( ray, bvh.bounds[idx], tMin, tMax ) ) continue;
		if ( tMin > maxDist ) continue;

		if ( node.getCount() > 0 ) {
			for ( auto i = 0; i < node.getCount(); ++i) outIndices.emplace_back(bvh.indices[node.start + i]);
		} else {
			stack.push(node.left);
			stack.push(node.right);
		}
	}
}
// query a BVH with a ray via recursion
void impl::queryBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, pod::BVH::index_t nodeID, float maxDist ) {
	if ( !bvh.flatNodes.empty() ) return impl::queryFlatBVH( bvh, ray, outIndices, maxDist );

	if ( nodeID == 0 ) outIndices.reserve(limen::physics::settings.reserveCount);

	const auto& node = bvh.nodes[nodeID];
	float tMin, tMax;
	//if ( node.isAsleep() ) return;
	if ( !impl::rayAabbIntersect( ray, bvh.bounds[nodeID], tMin, tMax ) ) return;
	if ( tMin > maxDist ) return;

	if ( node.getCount() > 0 ) {
		for ( auto i = 0; i < node.getCount(); ++i ) outIndices.emplace_back(bvh.indices[node.start + i]);
		return;
	}

	// recurse
	impl::queryBVH( bvh, ray, outIndices, node.left, maxDist );
	impl::queryBVH( bvh, ray, outIndices, node.right, maxDist );
}

void impl::queryFlatOverlaps( const pod::BVH& bvh, pod::BVH::pairs_t& outPairs ) {
	auto& nodes = bvh.flatNodes;
	auto& bounds = bvh.qBounds;
	auto& indices = bvh.indices;

	if ( nodes.empty() ) return;
	outPairs.reserve( limen::physics::settings.reserveCount );

	for ( pod::BVH::index_t a = 0; a < nodes.size(); ++a ) {
		const auto& nodeA = nodes[a];
		if ( nodeA.getCount() <= 0 || nodeA.isUnloaded() ) continue;

		const auto& boundsA = bounds[a];
		pod::BVH::index_t b = a + 1;
		while ( b < nodes.size() ) {
			const auto& nodeB = nodes[b];

			if ( ( nodeA.isAsleep() && nodeB.isAsleep() ) || nodeB.isUnloaded() || !impl::aabbOverlap( boundsA, bounds[b] ) ) {
				b = nodeB.getSkipIndex( b );
				continue;
			}

			if ( nodeB.getCount() > 0 ) {
				for ( pod::BVH::index_t ia = 0; ia < nodeA.getCount(); ++ia ) {
					for ( pod::BVH::index_t ib = 0; ib < nodeB.getCount(); ++ib ) {
						auto indexA = indices[nodeA.start + ia];
						auto indexB = indices[nodeB.start + ib];

						if ( indexA == indexB ) continue;
						if ( indexA > indexB ) std::swap(indexA, indexB);
						outPairs.emplace_back( indexA, indexB );
					}
				}
			}
			++b;
		}
	}

	impl::postprocessPairs( outPairs );
}
void impl::queryFlatOverlaps( const pod::BVH& bvhA, const pod::BVH& bvhB, pod::BVH::pairs_t& outPairs ) {
	auto& nodesA = bvhA.flatNodes;
	auto& boundsA = bvhA.qBounds;
	auto& indicesA = bvhA.indices;

	auto& nodesB = bvhB.flatNodes;
	auto& boundsB = bvhB.qBounds;
	auto& indicesB = bvhB.indices;

	if ( nodesA.empty() || nodesB.empty() ) return;
	outPairs.reserve(limen::physics::settings.reserveCount);

	STATIC_THREAD_LOCAL(pod::BVH::pairs_t, stack);
	stack.emplace_back(0, 0);

	pod::Vector3f scaleA = impl::computeDequantizeScale( bvhA.rootBounds );
	pod::Vector3f scaleB = impl::computeDequantizeScale( bvhB.rootBounds );

	while ( !stack.empty() ) {
		auto [a, b] = stack.back();
		stack.pop_back();

		const auto& nodeA = nodesA[a];
		const auto& nodeB = nodesB[b];

		if ( (nodeA.isAsleep() && nodeB.isAsleep()) || nodeA.isUnloaded() || nodeB.isUnloaded() ) continue;

		pod::AABB floatA = impl::dequantizeAABB( boundsA[a], bvhA.rootBounds, scaleA );
		pod::AABB floatB = impl::dequantizeAABB( boundsB[b], bvhB.rootBounds, scaleB );

		if ( !impl::aabbOverlap( floatA, floatB ) ) continue;

		bool isLeafA = (nodeA.getCount() > 0);
		bool isLeafB = (nodeB.getCount() > 0);

		if ( isLeafA && isLeafB ) {
			for ( pod::BVH::index_t ia = 0; ia < nodeA.getCount(); ++ia ) {
				for ( pod::BVH::index_t ib = 0; ib < nodeB.getCount(); ++ib ) {
					auto indexA = indicesA[nodeA.start + ia];
					auto indexB = indicesB[nodeB.start + ib];
					outPairs.emplace_back(indexA, indexB);
				}
			}
		}
		else if ( isLeafA ) {
			pod::BVH::index_t rightB = bvhB.flatNodes[b + 1].getSkipIndex( b + 1 );
			stack.emplace_back(a, b + 1);
			stack.emplace_back(a, rightB);
		}
		else if ( isLeafB ) {
			pod::BVH::index_t rightA = bvhA.flatNodes[a + 1].getSkipIndex( a + 1 );
			stack.emplace_back(a + 1,  b);
			stack.emplace_back(rightA, b);
		}
		else {
			pod::BVH::index_t rightA = bvhA.flatNodes[a + 1].getSkipIndex( a + 1 );
			pod::BVH::index_t rightB = bvhB.flatNodes[b + 1].getSkipIndex( b + 1 );

			stack.emplace_back(a + 1, b + 1);
			stack.emplace_back(a + 1, rightB);
			stack.emplace_back(rightA, b + 1);
			stack.emplace_back(rightA, rightB);
		}
	}
	impl::postprocessPairs( outPairs );
}

void impl::queryFlatOverlaps( const pod::BVH& bvhA, const pod::Transform<>& tA, const pod::BVH& bvhB, const pod::Transform<>& tB, pod::BVH::pairs_t& outPairs ) {
	const auto relTransform = ::relativeOf( tA, tB );
	const auto inverseScaleA = limen::vector::divide( 1.0f, tA.scale );
	auto& nodesA = bvhA.flatNodes;
	auto& boundsA = bvhA.qBounds;
	auto& indicesA = bvhA.indices;

	auto& nodesB = bvhB.flatNodes;
	auto& boundsB = bvhB.qBounds;
	auto& indicesB = bvhB.indices;

	if ( nodesA.empty() || nodesB.empty() ) return;
	outPairs.reserve(limen::physics::settings.reserveCount);

	STATIC_THREAD_LOCAL(pod::BVH::pairs_t, stack);
	stack.emplace_back(0, 0);

	pod::Vector3f scaleA = (bvhA.rootBounds.max - bvhA.rootBounds.min) / 65535.0f;
	pod::Vector3f scaleB = (bvhB.rootBounds.max - bvhB.rootBounds.min) / 65535.0f;

	while ( !stack.empty() ) {
		auto [a, b] = stack.back();
		stack.pop_back();

		const auto& nodeA = nodesA[a];
		const auto& nodeB = nodesB[b];

		if ( (nodeA.isAsleep() && nodeB.isAsleep()) || nodeA.isUnloaded() || nodeB.isUnloaded() ) continue;

		pod::AABB floatA = impl::dequantizeAABB( boundsA[a], bvhA.rootBounds, scaleA );
		pod::AABB floatB = impl::dequantizeAABB( boundsB[b], bvhB.rootBounds, scaleB );

		pod::AABB boundsB_in_A = ::inA( floatB, relTransform, inverseScaleA );

		if ( !impl::aabbOverlap( floatA, boundsB_in_A ) ) continue;

		bool isLeafA = (nodeA.getCount() > 0);
		bool isLeafB = (nodeB.getCount() > 0);

		if ( isLeafA && isLeafB ) {
			for ( pod::BVH::index_t ia = 0; ia < nodeA.getCount(); ++ia ) {
				for ( pod::BVH::index_t ib = 0; ib < nodeB.getCount(); ++ib ) {
					auto indexA = indicesA[nodeA.start + ia];
					auto indexB = indicesB[nodeB.start + ib];
					outPairs.emplace_back(indexA, indexB);
				}
			}
		}
		else if ( isLeafA ) {
			pod::BVH::index_t rightB = nodesB[b + 1].getSkipIndex( b + 1 );
			stack.emplace_back(a, b + 1);
			stack.emplace_back(a, rightB);
		}
		else if ( isLeafB ) {
			pod::BVH::index_t rightA = nodesA[a + 1].getSkipIndex( a + 1 );
			stack.emplace_back(a + 1,  b);
			stack.emplace_back(rightA, b);
		}
		else {
			pod::BVH::index_t rightA = nodesA[a + 1].getSkipIndex( a + 1 );
			pod::BVH::index_t rightB = nodesB[b + 1].getSkipIndex( b + 1 );

			stack.emplace_back(a + 1, b + 1);
			stack.emplace_back(a + 1, rightB);
			stack.emplace_back(rightA, b + 1);
			stack.emplace_back(rightA, rightB);
		}
	}
	impl::postprocessPairs( outPairs );
}

void impl::queryFlatBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices ) {
	auto& nodes = bvh.flatNodes;
	auto& indices = bvh.indices;

	if ( nodes.empty() ) return;
	outIndices.reserve(limen::physics::settings.reserveCount);

	if ( !impl::aabbOverlap( bounds, bvh.rootBounds ) ) return;

	pod::Vector3f invScale = impl::computeQuantizeScale( bvh.rootBounds );
	pod::qAABB query = impl::quantizeAABB( bounds, bvh.rootBounds, invScale );
	pod::BVH::index_t idx = 0;
	while ( idx < nodes.size() ) {
		const auto& node = nodes[idx];

		if ( !node.isAsleep() && !node.isUnloaded() && impl::aabbOverlap( query, bvh.qBounds[idx] ) ) {
			if ( node.getCount() > 0 ) {
				for ( auto i = 0; i < node.getCount(); ++i ) {
					outIndices.emplace_back( indices[node.start + i] );
				}
			}
			++idx;
		} else {
			idx = node.getSkipIndex( idx );
		}
	}
}

void impl::queryFlatBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist ) {
	auto& nodes = bvh.flatNodes;
	auto& indices = bvh.indices;

	outIndices.reserve(limen::physics::settings.reserveCount);

	pod::BVH::index_t idx = 0;
	pod::Vector3f scale = (bvh.rootBounds.max - bvh.rootBounds.min) / 65535.0f;
	while ( idx < nodes.size() ) {
		const auto& node = nodes[idx];
		float tMin, tMax;

		// (a body at rest is still in the way: asleep only spares the pairs)
		if ( !node.isUnloaded() ) {
			pod::AABB bounds = impl::dequantizeAABB( bvh.qBounds[idx], bvh.rootBounds, scale );

			if ( impl::rayAabbIntersect( ray, bounds, tMin, tMax ) && tMin <= maxDist ) {
				if ( node.getCount() > 0 ) {
					for ( auto i = 0; i < node.getCount(); ++i ) {
						outIndices.emplace_back( indices[node.start + i] );
					}
				}
				++idx;
				continue;
			}
		}
		idx = node.getSkipIndex( idx );
	}
}

void impl::postprocessPairs( pod::BVH::pairs_t& pairs ) {
	std::sort(pairs.begin(), pairs.end());
	pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
}

void limen::bvh::flagAsActive( pod::BVH& bvh, uint32_t index, bool active ) {
	if ( !bvh.flatNodes.empty() ) {
		for ( auto& node : bvh.flatNodes ) {
			if ( node.getCount() > 0 ) {
				auto [ viewID, triID ] = pod::BVH::unpackID( bvh.indices[node.start] );
				if ( viewID != index ) continue;
				node.setUnloaded(!active);
			}
		}
	} else if ( !bvh.nodes.empty() ) {
		for ( auto& node : bvh.nodes ) {
			if ( node.getCount() > 0 ) {
				auto [ viewID, triID ] = pod::BVH::unpackID( bvh.indices[node.start] );
				if ( viewID != index ) continue;
				node.setUnloaded(!active);
			}
		}
	}
}

void limen::bvh::flagAsActive( pod::BVH& bvh, const limen::stl::vector<std::pair<size_t, pod::DrawCommand>>& updates ) {
	if ( updates.empty() ) return;

	size_t maxID = 0;
	for ( const auto& [drawID, cmd] : updates ) {
		if ( drawID > maxID ) maxID = drawID;
	}

	limen::stl::vector<int8_t> states( maxID + 1, -1 );
	for ( const auto& [drawID, cmd] : updates ) {
		states[drawID] = (cmd.vertices > 0 && cmd.indices > 0) ? 1 : 0;
	}

	if ( !bvh.flatNodes.empty() ) {
		for ( auto& node : bvh.flatNodes ) {
			if ( node.getCount() > 0 ) {
				auto [ viewID, triID ] = pod::BVH::unpackID( bvh.indices[node.start] );
				if ( viewID < states.size() ) {
					int8_t state = states[viewID];
					if ( state != -1 ) {
						node.setUnloaded(state == 0);
					}
				}
			}
		}
	} else if ( !bvh.nodes.empty() ) {
		for ( auto& node : bvh.nodes ) {
			if ( node.getCount() > 0 ) {
				auto [ viewID, triID ] = pod::BVH::unpackID( bvh.indices[node.start] );
				if ( viewID < states.size() ) {
					int8_t state = states[viewID];
					if ( state != -1 ) {
						node.setUnloaded(state == 0);
					}
				}
			}
		}
	}
}

size_t limen::bvh::serialize( const pod::BVH& bvh, limen::stl::vector<uint8_t>& outBuffer, uint32_t offset ) {
	limen::stl::writer writer( outBuffer, offset, true );

	writer.write( (uint32_t)( bvh.indices.size() ) );
	writer.write( (uint32_t)( bvh.nodes.size() ) );
	writer.write( (uint32_t)( bvh.flatNodes.size() ) );
	writer.write( bvh.rootBounds );

	if ( !bvh.indices.empty() ) writer.write( bvh.indices );
	if ( !bvh.nodes.empty() ) { writer.write( bvh.nodes ); writer.write( bvh.bounds ); }
	if ( !bvh.flatNodes.empty() ) { writer.write( bvh.flatNodes ); writer.write( bvh.qBounds ); }

	return writer.offset() - offset;
}

bool limen::bvh::deserialize( pod::BVH& bvh, const limen::stl::vector<uint8_t>& buffer, uint32_t offset, uint32_t length ) {
	limen::stl::reader reader( buffer, offset, length > 0 ? length : buffer.size(), true, true );

	const uint32_t* pNumIndices = reader.read<uint32_t>();
	const uint32_t* pNumNodes = reader.read<uint32_t>();
	const uint32_t* pNumFlat = reader.read<uint32_t>();
	const pod::AABB* pRootBounds = reader.read<pod::AABB>();

	if ( !pNumIndices || !pNumNodes || !pNumFlat || !pRootBounds ) return false;

	uint32_t numIndices = *pNumIndices;
	uint32_t numNodes   = *pNumNodes;
	uint32_t numFlat	= *pNumFlat;

	bvh.rootBounds = *pRootBounds;
	bvh.indices.clear();
	bvh.nodes.clear();
	bvh.bounds.clear();
	bvh.flatNodes.clear();
	bvh.qBounds.clear();

	if ( numIndices > 0 ) {
		if ( !reader.read( numIndices, bvh.indices ) ) return false;
	}

	if ( numNodes > 0 ) {
		if ( numFlat > 0 ) {
			reader.skip( numNodes * sizeof(pod::BVH::Node) );
			reader.skip( numNodes * sizeof(pod::AABB) );
		} else {
			if ( !reader.read( numNodes, bvh.nodes ) ) return false;
			if ( !reader.read( numNodes, bvh.bounds ) ) return false;	
		}
	}

	if ( numFlat > 0 ) {
		if ( !reader.read( numFlat, bvh.flatNodes ) ) return false;
		if ( !reader.read( numFlat, bvh.qBounds ) ) return false;
	}

	bvh.dirty = false;
	return true;
}

void limen::bvh::build( pod::BVH& bvh, const limen::Mesh& mesh ) {
	return impl::buildMeshBVH( bvh, mesh, limen::physics::settings.meshBvhCapacity );
}