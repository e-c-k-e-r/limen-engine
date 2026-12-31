#pragma once

#include "../structs.h"

namespace impl {	
	pod::BVH::index_t buildBVHNode( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds, pod::BVH::index_t start, pod::BVH::index_t end, pod::BVH::index_t capacity = 2 );
	pod::BVH::index_t buildBVHNode_SAH( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds, pod::BVH::index_t start, pod::BVH::index_t end, pod::BVH::index_t capacity = 4 );

	void buildBroadphaseBVH( pod::BVH& bvh, const limen::stl::vector<pod::PhysicsBody*>& bodies, pod::BVH::index_t capacity = 2, bool filters = false, bool filterType = false );
	void buildMeshBVH( pod::BVH& bvh, const limen::Mesh& mesh, pod::BVH::index_t capacity = 4 );
	void buildConvexHullBVH( pod::BVH& bvh, const limen::Mesh& mesh, pod::BVH::index_t capacity = 1 );
	
	pod::BVH::UpdatePolicy::Decision decideBVHUpdate( pod::BVH& bvh, limen::stl::vector<pod::PhysicsBody*>& bodies, const pod::BVH::UpdatePolicy& policy, size_t frameCounter );
	void refitBVH( pod::BVH& bvh, const limen::stl::vector<pod::AABB>& bounds );
	void refitBVH( pod::BVH& bvh, const limen::stl::vector<pod::PhysicsBody*>& bodies );
	void refitBVH( pod::BVH& bvh, const limen::Mesh& mesh );
	
	pod::BVH::index_t flattenBVH( pod::BVH& bvh, pod::BVH::index_t nodeID );

	void traverseNodePair(const pod::BVH& bvh, pod::BVH::index_t nodeAID, pod::BVH::index_t nodeBID, pod::BVH::pairs_t& pairs);
	void traverseNodePair( const pod::BVH& bvhA, pod::BVH::index_t nodeAID, const pod::BVH& bvhB, pod::BVH::index_t nodeBID, pod::BVH::pairs_t& pairs );
	void traverseNodePair( const pod::BVH& bvhA, pod::BVH::index_t nodeAID, const pod::BVH& bvhB, pod::BVH::index_t nodeBID, const pod::Transform<>& relTransform, const pod::Vector3f& inverseScaleA, pod::BVH::pairs_t& pairs );
	void traverseBVH( const pod::BVH& bvh, pod::BVH::index_t nodeID, pod::BVH::pairs_t& pairs );
	
	void queryOverlaps( const pod::BVH& bvh, pod::BVH::pairs_t& outPairs );
	void queryOverlaps( const pod::BVH& bvhA, const pod::BVH& bvhB, pod::BVH::pairs_t& outPairs );
	// two bodies' BVHs, each in its body's space: b's nodes are put in a's through both transforms, their scales too
	void queryOverlaps( const pod::BVH& bvhA, const pod::Transform<>& tA, const pod::BVH& bvhB, const pod::Transform<>& tB, pod::BVH::pairs_t& outPairs );
	
	void queryBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices );
	// what is in a place, at rest too (asleep only spares the pairs, as for a ray): a sweep's
	void queryBVHPlace( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices );
	void queryBVH( const pod::BVH& bvh, const pod::PhysicsBody& body, limen::stl::vector<pod::BVH::index_t>& outIndices );
	void queryBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices, pod::BVH::index_t nodeID );
	void queryBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist = FLT_MAX );
	void queryBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, pod::BVH::index_t nodeID, float maxDist = FLT_MAX );
	
	// a world's bodies by its BVHs, near a ray (within maxDist) or in a place (a sweep's, at rest too); while one was built before a body was taken
	// away (its indices are other bodies', past the end) every body whose bounds meet it instead
	void queryWorld( const limen::physics::World& world, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist = FLT_MAX );
	void queryWorldPlace( const limen::physics::World& world, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices );

	void queryFlatOverlaps( const pod::BVH& bvh, pod::BVH::pairs_t& outPairs );
	void queryFlatOverlaps( const pod::BVH& bvhA, const pod::BVH& bvhB, pod::BVH::pairs_t& outPairs );
	void queryFlatOverlaps( const pod::BVH& bvhA, const pod::Transform<>& tA, const pod::BVH& bvhB, const pod::Transform<>& tB, pod::BVH::pairs_t& outPairs );
	void queryFlatBVH( const pod::BVH& bvh, const pod::AABB& bounds, limen::stl::vector<pod::BVH::index_t>& outIndices );
	void queryFlatBVH( const pod::BVH& bvh, const pod::Ray& ray, limen::stl::vector<pod::BVH::index_t>& outIndices, float maxDist = FLT_MAX );
	
	void postprocessPairs( pod::BVH::pairs_t& pairs );

}

namespace limen {
	namespace bvh {
		void LIMEN_API build( pod::BVH& bvh, const limen::Mesh& mesh );
		size_t LIMEN_API serialize( const pod::BVH& bvh, limen::stl::vector<uint8_t>& outBuffer, uint32_t offset = 0 );
		bool LIMEN_API deserialize( pod::BVH& bvh, const limen::stl::vector<uint8_t>& buffer, uint32_t offset = 0, uint32_t length = 0 );
		void LIMEN_API flagAsActive( pod::BVH& bvh, uint32_t index, bool active );
		void LIMEN_API flagAsActive( pod::BVH& bvh, const limen::stl::vector<std::pair<size_t, pod::DrawCommand>>& updates );
	}
}