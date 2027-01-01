#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <functional>
#include <mutex>

#if !LIMEN_ENV_DREAMCAST
namespace limen {
	namespace gi {
		// static world as a signed distance in bricks of voxels, banded around surfaces, looked up by position not owner
		constexpr uint32_t BRICK_SIZE = 8; // voxels along a side of a brick
		constexpr uint32_t BRICK_VOXELS = BRICK_SIZE * BRICK_SIZE * BRICK_SIZE;
		constexpr int16_t VOXEL_UNKNOWN = INT16_MAX;

		struct LIMEN_API Voxel {
			int16_t distance = VOXEL_UNKNOWN;
			uint16_t material = 0;
			uint16_t normal = 0;
			uint16_t lightmap = 0;
			uint16_t s = 0, t = 0;
		};
		static_assert( sizeof(Voxel) == 12, "a voxel is 12 bytes" );

		struct LIMEN_API Brick {
			pod::Vector3i cell = {};
			uint32_t owner = 0;
			Voxel voxels[BRICK_VOXELS]; // x, then y, then z
			// the voxels a light's surface took (Triangle::light): a bit each, in the order of `voxels`
			uint64_t lit[BRICK_VOXELS / 64] = {};
			bool isLit( uint32_t v ) const { return ( this->lit[v >> 6] >> ( v & 63u ) ) & 1u; }
			void setLit( uint32_t v, bool on ) { if ( on ) this->lit[v >> 6] |= uint64_t( 1 ) << ( v & 63u ); else this->lit[v >> 6] &= ~( uint64_t( 1 ) << ( v & 63u ) ); }
		};

		struct LIMEN_API Triangle {
			pod::Vector3f points[3];
			pod::Vector3f normal = { 0, 1, 0 };
			uint32_t material = 0; // the index of its material in the scene's
			int32_t lightmap = -1;
			pod::Vector2f st[3] = {};
			// its material sends light (pod::Material::colorLight): the voxels it passes through are of it over nearer surfaces, a light in a
			// slot narrower than a voxel (Portal's recessed strips at the walls' feet) was none of them and sent nothing
			bool light = false;
		};

		// the point of the triangle nearest to `point`
		pod::Vector3f LIMEN_API closestPoint( const pod::Vector3f& point, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c );
		uint16_t LIMEN_API packNormal( const pod::Vector3f& normal );
		pod::Vector3f LIMEN_API unpackNormal( uint16_t packed );

		class LIMEN_API BrickGrid {
		public:
			// a brick's owner by its centre, 0 for all when unset
			std::function<uint32_t( const pod::Vector3f& )> owner;

			BrickGrid( float voxelSize = 0.25f, uint32_t band = 3 );
			// band of the triangle is written where nearer than what is there; a light's surface is what a voxel within a voxel of it is of
			void add( const Triangle& triangle );
			void clear();

			const Brick* find( const pod::Vector3i& cell ) const;
			pod::Vector3i cellOf( const pod::Vector3f& point ) const;
			// takes what is nearer from `other`, grids need the same voxel size and band
			void merge( const BrickGrid& other );
			// the voxel the point is in: NULL when the brick is not there or nothing was near the voxel
			const Voxel* voxelAt( const pod::Vector3f& point ) const;
			// distance of the voxel holding the point, metres within the band; false when there is none
			bool distance( const pod::Vector3f& point, float& distance ) const;

			float voxelSize() const { return this->m_voxelSize; }
			float brickSize() const { return this->m_voxelSize * BRICK_SIZE; }
			float bandSize() const { return this->m_voxelSize * this->m_band; }
			const limen::stl::vector<Brick>& bricks() const { return this->m_bricks; }
			size_t known() const { return this->m_known; } // the voxels that have a distance
		private:
			Brick& obtain( const pod::Vector3i& cell );
			// whether q replaces existing: nearer, or as near and in front
			static bool replaces( int16_t q, int16_t existing );
			float m_voxelSize;
			uint32_t m_band;
			size_t m_known = 0;
			limen::stl::vector<Brick> m_bricks;
			limen::stl::unordered_map<uint64_t, uint32_t> m_index;
		};

		// a slice of the map's partition by auxID, its own grid: what streams in and out together
		// evicting it takes only its own surfaces, the grid the shaders read is the merge of the slices
		struct LIMEN_API StaticSlice {
			BrickGrid grid;
			uint64_t signature = 0;
			size_t triangles = 0;
			uint64_t building = 0;
			size_t drawAt = 0, triangleAt = 0;
		};
		struct LIMEN_API StaticWorld {
			std::mutex mutex;
			limen::stl::string name;
			limen::stl::unordered_map<uint32_t, limen::stl::string> caches; // each instance's mask cache name by its token, read once
			limen::stl::unordered_map<limen::stl::string, StaticSlice> slices; // by the node, then the slice
			// cell of the eye the slices were built for, in steps of half the reach
			pod::Vector3i center = {};
			bool centered = false;
			bool more = false;
		};
	}
}
#endif
