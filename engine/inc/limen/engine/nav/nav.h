#pragma once


#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/engine/property/property.h>

#include <cstdint>
#include <functional>

namespace limen { class Entity; }
namespace limen {
	namespace nav {
		enum LinkKind : uint8_t {
			WALK = 0,
			LADDER = 1,
		};

		struct LIMEN_API Link {
			uint32_t to = 0; // the index of the area
			pod::Vector3f a = {}, b = {};
			pod::Vector3f exit = {};
			uint8_t kind = WALK;
		};

		struct LIMEN_API Area {
			uint32_t key = 0; // what the map called it
			float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
			float y[4] = {};
			int32_t place = -1; // the index in `Mesh::places`, or -1
			uint32_t flags = 0;
			limen::stl::vector<Link> links;
			// its shape where it is not its box: a convex polygon on a plane (Dark's path cells), its corners in order about it; x0..z1 its box
			limen::stl::vector<pod::Vector3f> corners;

			// the height of the surface under a point of it (the corners are bilinear; a polygon's, its plane)
			float height( float x, float z ) const;
			bool contains( float x, float z, float margin = 0.0f ) const;
			pod::Vector3f centre() const;
		};

		struct LIMEN_API Mesh {
			limen::stl::vector<Area> areas;
			limen::stl::vector<limen::stl::string> places;

			// an area (its index); `finish` after the last
			uint32_t add( const Area& area );
			// link between areas, across their edge or nearest points, both ways when `both`
			void link( uint32_t from, uint32_t to, bool both = true );
			// same across the part of the edge that can be crossed (`a` to `b`, in the plane)
			void linkAcross( uint32_t from, uint32_t to, const pod::Vector3f& a, const pod::Vector3f& b, bool both = true );
			void ladder( uint32_t from, uint32_t to, const pod::Vector3f& on, const pod::Vector3f& off, bool both = true );
			// the point lookup: built once all of it is in
			void finish();

			int32_t locate( const pod::Vector3f& at, float above = 0.6f, float below = 3.0f ) const;
			// the nearest area within `distance` (its nearest point `where`); with `reaches`, the nearest whose point it says is reached (none: the nearest)
			int32_t nearest( const pod::Vector3f& at, float distance, pod::Vector3f* where = NULL, const std::function<bool( const pod::Vector3f& )>& reaches = {} ) const;
			// the index of the area that has this key, or -1
			int32_t index( uint32_t key ) const;
			// how many links there are
			size_t links() const;
			// the box of all of it (lo > hi when it is empty)
			void bounds( pod::Vector3f& lo, pod::Vector3f& hi ) const;

			limen::stl::unordered_map<uint32_t, uint32_t> keys;
			float cell = 4.0f;
			limen::stl::unordered_map<int64_t, limen::stl::vector<uint32_t>> grid;
			bool finished = false;
		};

		// the mesh as bytes, kept by the graph when saved, and back. `unpack` reports what's wrong, little endian
		limen::stl::vector<uint8_t> LIMEN_API pack( const Mesh& mesh );
		bool LIMEN_API unpack( const uint8_t* data, size_t size, Mesh& out, limen::stl::string& error );
		// a file of another format, read by the reader an importer registered for its extension (Source's .nav); false and why when none can
		using Reader = bool (*)( const limen::stl::vector<uint8_t>& bytes, Mesh& out, limen::stl::string& error );
		void LIMEN_API registerReader( const limen::stl::string& extension, Reader reader );
		bool LIMEN_API unregisterReader( const limen::stl::string& extension );
		bool LIMEN_API read( const limen::stl::string& filename, Mesh& out, limen::stl::string& error );

		struct LIMEN_API Step {
			pod::Vector3f at = {};
			uint8_t kind = WALK;
			int32_t area = -1; // the area that it is in
		};
		struct LIMEN_API Path {
			limen::stl::vector<Step> steps;
			bool complete = false;
			float length = 0.0f;
			size_t expanded = 0; // areas that the search looked at
			int32_t from = -1, to = -1; // the areas of the two ends
		};
		struct LIMEN_API Query {
			float radius = 0.3f; // how far from a corner the way keeps
			size_t expand = 200000; // at most this many areas are looked at
			float above = 0.6f, below = 3.0f; // for `locate` of the two ends
			float snap = 3.0f;
			// whether one place reaches another straight (the mesh's space): an end off the mesh is put on the nearest area it reaches, not one
			// behind a rail (Source's NearestNodeToPoint, its visibility checked), else the nearest; none: the nearest
			std::function<bool( const pod::Vector3f& from, const pod::Vector3f& to )> reaches;
			// a link not taken now, by its areas (one a walker found it could not get along: Source's stale links); none: all are
			std::function<bool( uint32_t from, uint32_t to )> skips;
		};
		Path LIMEN_API find( const Mesh& mesh, const pod::Vector3f& from, const pod::Vector3f& to, const Query& query = Query{} );
		// the doors its walkers open (Movers with mover.npcs) within `range` m of `at` across (3 up or down) told to Open by `opener`, each no sooner
		// than `cooldown` s after it last told it (`opened`: when, by door)
		void LIMEN_API openDoors( limen::Entity& opener, const pod::Vector3f& at, float range, float cooldown, limen::stl::unordered_map<size_t, double>& opened );

		// mesh for a generated world: sample the ground in cells of `cell`, merge walkable ones
		struct LIMEN_API BuilderSettings { float cell = 0.5f, step = 0.45f, flat = 0.08f; };
		class LIMEN_API Builder {
		public:
			typedef BuilderSettings Settings;
			typedef std::function<void( float x, float z, limen::stl::vector<float>& floors )> Floors; // the floors at the place, in any order
			typedef std::function<bool( const pod::Vector3f& from, const pod::Vector3f& to )> Blocked;
			Builder( float x0, float z0, float x1, float z1, const Settings& settings = Settings{} );
			// at most `budgetMs` of the work (at least a row); true when there is no more of it
			bool advance( const Floors& floors, const Blocked& blocked, double budgetMs = 4.0 );
			float progress() const; // 0 to 1
			// rectangles and links reachable from `seeds`, each tagged with its `place` from `regions`
			typedef std::function<int32_t( float x, float z )> Regions;
			void finish( Mesh& out, const limen::stl::vector<pod::Vector3f>& seeds = {}, const Regions& regions = Regions() ) const;
			size_t cells() const { return m_nodes.size(); }
		private:
			struct Node { float y = 0; int32_t east = -1, north = -1; };
			Settings m_settings;
			float m_x0, m_z0;
			int32_t m_width, m_depth;
			int32_t m_phase = 0, m_row = 0; // 0 sampling, 1 linking, 2 done
			limen::stl::vector<uint32_t> m_first;
			limen::stl::vector<Node> m_nodes;
		};

		// a world graph's nav keys: packed mesh (base64) or file, auto-build cell size (0 = none), build seeds, places (rects x, z, w, d),
		// town houses (yaw, furniture by kind)
		struct LIMEN_API World {
			struct LIMEN_API Place { limen::stl::string name; limen::stl::vector<pod::Vector4f> rects; static const limen::property::Table& properties(); };
			struct LIMEN_API House { limen::stl::string name; float yaw = 0; limen::stl::unordered_map<limen::stl::string, pod::Vector3f> furniture; static const limen::property::Table& properties(); };
			limen::stl::string mesh, file;
			float build = 0;
			limen::stl::vector<pod::Vector3f> seeds;
			limen::stl::vector<Place> places;
			limen::stl::vector<House> houses;
			static const limen::property::Table& properties();
		};
	}
}
