#pragma once

#include <limen/config.h>
#include <limen/utils/math/shapes.h>
#include <limen/utils/memory/vector.h>
#include <utility>

namespace pod {
	struct BVH {
		typedef uint32_t index_t;
		typedef std::pair<index_t,index_t> pair_t;
		typedef limen::stl::vector<pair_t> pairs_t;
		
		static constexpr pod::BVH::index_t VIEW_SHIFT = 16;
		static constexpr pod::BVH::index_t TRI_MASK   = 0xFFFF;

		static inline pod::BVH::index_t packID( pod::BVH::index_t viewID, pod::BVH::index_t triID ) {
			return (viewID << VIEW_SHIFT) | (triID & TRI_MASK);
		}
		static inline std::pair<pod::BVH::index_t, pod::BVH::index_t> unpackID( pod::BVH::index_t packedID ) {
			return std::make_pair( packedID >> VIEW_SHIFT, packedID & TRI_MASK );
		}
		struct Node {
			BVH::index_t left = 0;
			BVH::index_t right = 0;
			BVH::index_t start = 0;
			BVH::index_t flags = 0;

			BVH::index_t getCount() const { return flags & 0x3FFFFFFF; }
			bool isAsleep() const { return (flags & 0x80000000u) != 0; }
			bool isUnloaded() const { return (flags & 0x40000000u) != 0; }

			void setCount(BVH::index_t c) { flags = (flags & 0xC0000000u) | (c & 0x3FFFFFFF); }
			void setAsleep(bool a) { flags = (flags & ~0x80000000u) | (a ? 0x80000000u : 0); }
			void setUnloaded(bool u) { flags = (flags & ~0x40000000u) | (u ? 0x40000000u : 0); }
		};

		struct FlatNode {
			union {
				BVH::index_t start;
				BVH::index_t skipIndex;
			};
			BVH::index_t flags = 0;

			BVH::index_t getCount() const { return flags & 0x3FFFFFFF; }
			bool isAsleep() const { return (flags & 0x80000000u) != 0; }
			bool isUnloaded() const { return (flags & 0x40000000u) != 0; }

			void setCount(BVH::index_t c) { flags = (flags & 0xC0000000u) | (c & 0x3FFFFFFF); }
			void setAsleep(bool a) { flags = (flags & ~0x80000000u) | (a ? 0x80000000u : 0); }
			void setUnloaded(bool u) { flags = (flags & ~0x40000000u) | (u ? 0x40000000u : 0); }
			
			BVH::index_t getSkipIndex( BVH::index_t idx ) const { return (getCount() > 0) ? (idx + 1) : skipIndex; }
		};
		struct UpdatePolicy {
			enum class Decision {
				NONE,	// do nothing
				REFIT,   // refit bounds
				REBUILD  // rebuild from scratch
			};
			float displacementThreshold = 0.25f; // 25% of AABB size
			float overlapThreshold = 2.0f;	   // 2x growth in root surface area
			float dirtyRatioThreshold = 0.3f;	// 30% dirty bodies
			uint16_t maxFramesBeforeRebuild = 600;   // force rebuild every 600 frames
		};

		bool dirty = false;
		uint32_t removed = 0; // a world's: how many of its bodies had been taken away as it was built (one since: its indices may be others')

		pod::AABB rootBounds;
		limen::stl::vector<pod::BVH::index_t> indices;

		limen::stl::vector<pod::BVH::Node> nodes;
		limen::stl::vector<pod::BVH::FlatNode> flatNodes;
		
		limen::stl::vector<pod::AABB> bounds;
		limen::stl::vector<pod::qAABB> qBounds;
	};
}
