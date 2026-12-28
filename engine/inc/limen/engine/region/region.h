#pragma once

// which parts of a world are loaded as the viewer moves: regions such as grid cells, rooms or bsp leaves, scored by a policy, loaded by a provider

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/engine/property/property.h>

#include <cmath>
#include <cstdint>

namespace limen {
	namespace region {
		typedef uint32_t Id;
		constexpr Id NONE = 0xFFFFFFFFu;

		struct LIMEN_API Bounds {
			pod::Vector3f lo = {}, hi = {};
			bool valid = false;

			// grows the box to hold a point, the first point sets it
			void add( const pod::Vector3f& point ) { lo = valid ? limen::vector::min( lo, point ) : point; hi = valid ? limen::vector::max( hi, point ) : point; valid = true; }
			bool contains( const pod::Vector3f& point ) const;
			// distance from a point to the box, 0 inside
			float distance( const pod::Vector3f& point ) const;
			// touching counts
			bool overlaps( const Bounds& other ) const;
			float volume() const;
		};

		struct LIMEN_API Region {
			Bounds bounds;
			// the boxes `bounds` is the union of, where it holds more than they do (a BSP cluster's leaves, far apart); none: `bounds` alone
			limen::stl::vector<Bounds> parts;
			pod::Vector3f anchor = {};
			uint64_t key = 0;

			// the point distances between regions use: its box's middle, else its anchor
			pod::Vector3f center() const {
				return bounds.valid ? pod::Vector3f{ ( bounds.lo.x + bounds.hi.x ) * 0.5f, ( bounds.lo.y + bounds.hi.y ) * 0.5f, ( bounds.lo.z + bounds.hi.z ) * 0.5f } : anchor;
			}
		};

		class LIMEN_API Map {
		public:
			// a new region
			Id add( const Region& region );
			Id ensure( uint64_t key, const Region& region );
			Id find( uint64_t key ) const; // NONE when there is none

			// two regions touch, both ways, once. no portal `at` means halfway between centres
			void link( Id a, Id b );
			void link( Id a, Id b, const pod::Vector3f& at, float radius = -1.0f );
			const limen::stl::vector<Id>& neighbours( Id id ) const;
			const limen::stl::vector<pod::Vector3f>& portals( Id id ) const;
			const limen::stl::vector<float>& radii( Id id ) const; // and how wide each is
			// `to` is visible from `from`, one way (BSP PVS is per cluster and a superset)
			void see( Id from, Id to );
			const limen::stl::vector<Id>& visible( Id id ) const;

			size_t size() const { return regions.size(); }
			const Region& at( Id id ) const { return regions[id]; }
			bool has( Id id ) const { return id < regions.size(); }
			// smallest region whose box has the point, else nearest within `slack` metres; NONE if none
			Id locate( const pod::Vector3f& point, float slack = 0.0f ) const;
			// the regions whose box has a point in common with a box (by id)
			void overlapping( const Bounds& box, limen::stl::vector<Id>& out ) const;
			void clear();

		private:
			limen::stl::vector<Region> regions;
			limen::stl::vector<limen::stl::vector<Id>> links;
			limen::stl::vector<limen::stl::vector<pod::Vector3f>> points; // parallel to `links`
			limen::stl::vector<limen::stl::vector<float>> widths;
			limen::stl::vector<limen::stl::vector<Id>> sees; // parallel to `links`
			limen::stl::unordered_map<uint64_t, Id> keys;
		};

		// a view position and its region if known; portal walks start from the viewer's leaf, else the box holding the position
		struct Viewpoint {
			pod::Vector3f position = {};
			Id region = NONE;
		};

		struct Score {
			Id id = NONE;
			float value = 0.0f;
		};

		// regions within `limit` metres of a viewpoint scored by distance, from the nearest point of the box or the anchor
		void LIMEN_API scoreByDistance( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out );
		// level of detail (0 whole, 3 coarsest) for `distance` when `load` is the limit
		int LIMEN_API levelByDistance( float distance, float load, float whole = 0.0f, int previous = -1 );
		// region of each viewpoint and those up to `hops` links away, by hops
		void LIMEN_API scoreByHops( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, uint32_t hops, limen::stl::vector<Score>& out, float slack = 2.0f );
		// regions within `limit` metres of walking from the viewpoint, by distance to the nearest portal
		void LIMEN_API scoreByPath( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out, float slack = 2.0f );
		// regions seen through portals within `range` metres, along a line of sight cone through each portal
		void LIMEN_API scoreByView( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float range, limen::stl::vector<Score>& out, float slack = 2.0f );
		// score of boxes that aren't regions (world mesh draws) as the lowest of the regions each overlaps
		void LIMEN_API scoreByOverlap( size_t regions, const limen::stl::vector<limen::stl::vector<Id>>& overlapped, const limen::stl::vector<Score>& scores, limen::stl::vector<Score>& out );
		// regions seen from the viewpoint's regions within `limit` metres, by the PVS where there is one
		void LIMEN_API scoreByPvs( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out, float slack = 2.0f );
		// what may be seen from any of `count` points by the map's own visibility (a BSP's PVS): each region holding one (its parts', as scoreByPvs takes a
		// box) and what it sees, as bits by id (`words` of them); false when it cannot say, a point in no region or a map that sees nothing: all of it may be seen
		bool LIMEN_API seenFrom( const Map& map, const pod::Vector3f* points, size_t count, limen::stl::vector<uint32_t>& bits );
		// two sets of scores merged at the lower of each, `scale` puts the second in the first's measure
		void LIMEN_API mergeScores( const limen::stl::vector<Score>& a, const limen::stl::vector<Score>& b, float scale, limen::stl::vector<Score>& out );

		// cells of equal size around `origin`, for worlds without regions
		struct LIMEN_API Grid {
			pod::Vector3f origin = {};
			pod::Vector3f size = { 1.0f, 1.0f, 1.0f };

			pod::Vector3i cellOf( const pod::Vector3f& position ) const;
			uint64_t key( const pod::Vector3i& cell ) const;
			pod::Vector3i cell( uint64_t key ) const;
			Region region( const pod::Vector3i& cell ) const; // its box, and its middle as the anchor
		};
		// cells a viewpoint reaches within `reach` metres on every axis
		void LIMEN_API scoreGrid( Map& map, const Grid& grid, const limen::stl::vector<Viewpoint>& viewpoints, const pod::Vector3f& reach, float limit, limen::stl::vector<Score>& out );

		// loads and unloads a region's contents
		class LIMEN_API Provider {
		public:
			virtual ~Provider() = default;
			virtual void load( Id id ) = 0;
			virtual void unload( Id id ) = 0;
		};

		class LIMEN_API Streamer {
		public:
			enum State : uint8_t { UNLOADED = 0, LOADING, RESIDENT, UNLOADING };
			struct Settings {
				float load = 1.0f;
				float keep = 1.25f;
				uint32_t maxLoads = 0;
			} settings;
			// what an update decides
			struct Plan {
				limen::stl::vector<Id> load; // nearest first
				limen::stl::vector<Id> unload;
				bool more = false;
			};

			State state( Id id ) const { return id < states.size() ? State( states[id] ) : UNLOADED; }
			size_t count( State state ) const;
			// the regions that are in any state but unloaded, by id
			limen::stl::vector<Id> active() const;

			// what update would start for these scores, changing nothing
			Plan plan( const limen::stl::vector<Score>& scores ) const;
			Plan update( const limen::stl::vector<Score>& scores, Provider& provider );
			void loaded( Id id );
			void unloaded( Id id );
			// marks a region unloaded when its provider lost it unasked
			void forget( Id id );

		private:
			void ensure( Id id );

			limen::stl::vector<uint8_t> states;
		};

		// a region as an importer lists it, e.g. a bsp cluster or Dark room: box or anchor, visible id runs, its node and subtree, member nodes,
		// portals; `at` nan and radius < 0 are unset
		struct LIMEN_API Outline {
			struct LIMEN_API Portal { int64_t to = 0; pod::Vector3f at = { NAN, NAN, NAN }; float radius = -1; static const limen::property::Table& properties(); };
			int64_t id = 0;
			bool bounded = false, anchored = false;
			pod::Vector3f min = {}, max = {}, anchor = {};
			limen::stl::vector<pod::Vector3f> parts; // the boxes its box is the union of, a min then a max each, where it holds more than they do; none: its box
			limen::stl::vector<std::pair<int64_t, int64_t>> visible;
			int32_t node = -1;
			limen::stl::vector<int32_t> members;
			limen::stl::vector<Portal> portals;
			static const limen::property::Table& properties();
		};
		// a graph's `regions.list` and region keys per world chunk, `regions.chunks`
		struct LIMEN_API Layout {
			limen::stl::vector<Outline> regions;
			limen::stl::vector<limen::stl::vector<int64_t>> chunks;
			static const limen::property::Table& properties();
		};
	}
}
