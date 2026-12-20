#pragma once

// which parts of a world are loaded as the viewer moves: regions (grid cells, rooms, bsp leaves) wanted by a policy kept apart from what they're made of

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/engine/property/property.h>

#include <cmath>
#include <cstdint>

namespace uf {
	namespace region {
		typedef uint32_t Id;
		constexpr Id NONE = 0xFFFFFFFFu;

		struct UF_API Bounds {
			pod::Vector3f lo = {}, hi = {};
			bool valid = false;

			// the box grown to hold a point (the first one it holds: that point)
			void add( const pod::Vector3f& point ) { lo = valid ? uf::vector::min( lo, point ) : point; hi = valid ? uf::vector::max( hi, point ) : point; valid = true; }
			bool contains( const pod::Vector3f& point ) const;
			// how far the nearest point of the box is from a point (0 within it)
			float distance( const pod::Vector3f& point ) const;
			// whether two boxes have a point in common (touching is)
			bool overlaps( const Bounds& other ) const;
			float volume() const;
		};

		struct UF_API Region {
			Bounds bounds;
			pod::Vector3f anchor = {};
			uint64_t key = 0;

			// where it is, for what is measured between regions: the middle of its box, or its anchor
			pod::Vector3f center() const {
				return bounds.valid ? pod::Vector3f{ ( bounds.lo.x + bounds.hi.x ) * 0.5f, ( bounds.lo.y + bounds.hi.y ) * 0.5f, ( bounds.lo.z + bounds.hi.z ) * 0.5f } : anchor;
			}
		};

		class UF_API Map {
		public:
			// a new region
			Id add( const Region& region );
			Id ensure( uint64_t key, const Region& region );
			Id find( uint64_t key ) const; // NONE when there is none

			// two regions touch, both ways, once. no portal `at` means halfway between centres
			void link( Id a, Id b );
			void link( Id a, Id b, const pod::Vector3f& at, float radius = -1.0f );
			const uf::stl::vector<Id>& neighbours( Id id ) const;
			const uf::stl::vector<pod::Vector3f>& portals( Id id ) const;
			const uf::stl::vector<float>& radii( Id id ) const; // and how wide each is
			// `to` is visible from `from`, one way (BSP PVS is per cluster and a superset)
			void see( Id from, Id to );
			const uf::stl::vector<Id>& visible( Id id ) const;

			size_t size() const { return regions.size(); }
			const Region& at( Id id ) const { return regions[id]; }
			bool has( Id id ) const { return id < regions.size(); }
			// smallest region whose box has the point, else nearest within `slack` metres; NONE if none
			Id locate( const pod::Vector3f& point, float slack = 0.0f ) const;
			// the regions whose box has a point in common with a box (by id)
			void overlapping( const Bounds& box, uf::stl::vector<Id>& out ) const;
			void clear();

		private:
			uf::stl::vector<Region> regions;
			uf::stl::vector<uf::stl::vector<Id>> links;
			uf::stl::vector<uf::stl::vector<pod::Vector3f>> points; // parallel to `links`
			uf::stl::vector<uf::stl::vector<float>> widths;
			uf::stl::vector<uf::stl::vector<Id>> sees; // parallel to `links`
			uf::stl::unordered_map<uint64_t, Id> keys;
		};

		// where something looks from, and its region if known (portal walk follows the viewer's leaf, else the box with the position)
		struct Viewpoint {
			pod::Vector3f position = {};
			Id region = NONE;
		};

		struct Score {
			Id id = NONE;
			float value = 0.0f;
		};

		// regions within `limit` metres of a viewpoint scored by distance, from the nearest point of the box or the anchor
		void UF_API scoreByDistance( const Map& map, const uf::stl::vector<Viewpoint>& viewpoints, float limit, uf::stl::vector<Score>& out );
		// level of detail (0 whole, 3 coarsest) for `distance` when `load` is the limit
		int UF_API levelByDistance( float distance, float load, float whole = 0.0f, int previous = -1 );
		// region of each viewpoint and those up to `hops` links away, by hops
		void UF_API scoreByHops( const Map& map, const uf::stl::vector<Viewpoint>& viewpoints, uint32_t hops, uf::stl::vector<Score>& out, float slack = 2.0f );
		// regions within `limit` metres of walking from the viewpoint, by distance to the nearest portal
		void UF_API scoreByPath( const Map& map, const uf::stl::vector<Viewpoint>& viewpoints, float limit, uf::stl::vector<Score>& out, float slack = 2.0f );
		// regions seen through portals within `range` metres, along a line of sight cone through each portal
		void UF_API scoreByView( const Map& map, const uf::stl::vector<Viewpoint>& viewpoints, float range, uf::stl::vector<Score>& out, float slack = 2.0f );
		// score of boxes that aren't regions (world mesh draws) as the lowest of the regions each overlaps
		void UF_API scoreByOverlap( size_t regions, const uf::stl::vector<uf::stl::vector<Id>>& overlapped, const uf::stl::vector<Score>& scores, uf::stl::vector<Score>& out );
		// regions seen from the viewpoint's regions within `limit` metres, by the PVS where there is one
		void UF_API scoreByPvs( const Map& map, const uf::stl::vector<Viewpoint>& viewpoints, float limit, uf::stl::vector<Score>& out, float slack = 2.0f );
		// two sets of scores merged at the lower of each, `scale` puts the second in the first's measure
		void UF_API mergeScores( const uf::stl::vector<Score>& a, const uf::stl::vector<Score>& b, float scale, uf::stl::vector<Score>& out );

		// cells of equal size around `origin`, for worlds with no regions made
		struct UF_API Grid {
			pod::Vector3f origin = {};
			pod::Vector3f size = { 1.0f, 1.0f, 1.0f };

			pod::Vector3i cellOf( const pod::Vector3f& position ) const;
			uint64_t key( const pod::Vector3i& cell ) const;
			pod::Vector3i cell( uint64_t key ) const;
			Region region( const pod::Vector3i& cell ) const; // its box, and its middle as the anchor
		};
		// cells a viewpoint reaches within `reach` metres on every axis
		void UF_API scoreGrid( Map& map, const Grid& grid, const uf::stl::vector<Viewpoint>& viewpoints, const pod::Vector3f& reach, float limit, uf::stl::vector<Score>& out );

		// what regions are made of: bring one in, let one go
		class UF_API Provider {
		public:
			virtual ~Provider() = default;
			virtual void load( Id id ) = 0;
			virtual void unload( Id id ) = 0;
		};

		class UF_API Streamer {
		public:
			enum State : uint8_t { UNLOADED = 0, LOADING, RESIDENT, UNLOADING };
			struct Settings {
				float load = 1.0f;
				float keep = 1.25f;
				uint32_t maxLoads = 0;
				uint32_t maxUnloads = 0;
			} settings;
			// what an update decides
			struct Plan {
				uf::stl::vector<Id> load; // nearest first
				uf::stl::vector<Id> unload;
				bool more = false;
			};

			State state( Id id ) const { return id < states.size() ? State( states[id] ) : UNLOADED; }
			size_t count( State state ) const;
			// the regions that are in any state but unloaded, by id
			uf::stl::vector<Id> active() const;

			// pinned regions are not let go of (counted, unpin as many)
			void pin( Id id );
			void unpin( Id id );
			bool pinned( Id id ) const { return id < pins.size() && pins[id] > 0; }

			// What would be started for these scores (nothing is changed)
			Plan plan( const uf::stl::vector<Score>& scores ) const;
			Plan update( const uf::stl::vector<Score>& scores, Provider& provider );
			void loaded( Id id );
			void unloaded( Id id );
			// unload a region as if let go of, for what a provider lost unasked
			void forget( Id id );

		private:
			void ensure( Id id );

			uf::stl::vector<uint8_t> states;
			uf::stl::vector<uint16_t> pins;
		};

		// a region as an importer lists it (BSP cluster, Dark room): box or anchor, visible id runs, its node (+ everything below), member nodes,
		// portals (`at` NaN, radius < 0: unset)
		struct UF_API Outline {
			struct UF_API Portal { int64_t to = 0; pod::Vector3f at = { NAN, NAN, NAN }; float radius = -1; static const uf::property::Table& properties(); };
			int64_t id = 0;
			bool bounded = false, anchored = false;
			pod::Vector3f min = {}, max = {}, anchor = {};
			uf::stl::vector<std::pair<int64_t, int64_t>> visible;
			int32_t node = -1;
			uf::stl::vector<int32_t> members;
			uf::stl::vector<Portal> portals;
			static const uf::property::Table& properties();
		};
		// a graph's `regions.list`, and region keys per world chunk (`regions.chunks`)
		struct UF_API Layout {
			uf::stl::vector<Outline> regions;
			uf::stl::vector<uf::stl::vector<int64_t>> chunks;
			static const uf::property::Table& properties();
		};
	}
}
