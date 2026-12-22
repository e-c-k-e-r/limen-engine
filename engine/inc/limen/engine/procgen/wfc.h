#pragma once

// wave function collapse: tiles with a weight and a socket on each of six sides, equal sockets can touch

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>

#include <cstdint>

namespace limen {
	namespace wfc {
		enum Side : uint8_t { PX = 0, NX = 1, PY = 2, NY = 3, PZ = 4, NZ = 5 };

		struct LIMEN_API Tile {
			limen::stl::string name;
			float weight = 1.0f;
			uint32_t sockets[6] = {}; // by `Side`
			uint8_t rotation = 0;
			int32_t source = -1;
		};

		struct LIMEN_API TileSet {
			limen::stl::vector<Tile> tiles;
			// a tile; its index
			uint32_t add( const Tile& tile );
			uint32_t add( const limen::stl::string& name, float weight, uint32_t px, uint32_t nx, uint32_t py, uint32_t ny, uint32_t pz, uint32_t nz );
			// tile turned 1, 2, 3 quarter turns about y as "<name>.r1"..., skipped where identical
			limen::stl::vector<uint32_t> rotated( uint32_t tile );
			// whether `b` may be on the `side` of `a`
			bool fits( uint32_t a, Side side, uint32_t b ) const;
		};

		struct LIMEN_API Settings {
			int32_t width = 16, height = 1, depth = 16; // cells in x, y and z
			uint64_t seed = 1;
			uint32_t attempts = 64;
		};

		class LIMEN_API Solver {
		public:
			Solver( const TileSet& tiles, const Settings& settings );
			// cell is this tile / one of these (bit per tile, 64 to a word), false if that leaves none
			bool fix( int32_t x, int32_t y, int32_t z, uint32_t tile );
			bool allow( int32_t x, int32_t y, int32_t z, const limen::stl::vector<uint32_t>& tiles );
			// until every cell has a tile; false if the attempts run out. Fixed cells are left as they were
			bool run();
			// one cell (the one with the fewest left); true while there are cells that have more than one
			bool step();
			bool contradiction() const { return m_contradiction; }
			// the tile of a cell, or -1 where it has more than one
			int32_t tile( int32_t x, int32_t y, int32_t z ) const;
			// how many it may be
			uint32_t options( int32_t x, int32_t y, int32_t z ) const;
			size_t cells() const { return m_cells; }
			uint32_t attempts() const { return m_attempt; } // how many times it began again
		private:
			size_t index( int32_t x, int32_t y, int32_t z ) const;
			bool inside( int32_t x, int32_t y, int32_t z ) const;
			bool narrow( size_t cell, const uint64_t* allowed );
			bool propagate();
			void measure( size_t cell );
			void reset();
			uint64_t next();

			const TileSet& m_set;
			Settings m_settings;
			size_t m_cells = 0, m_words = 0;
			limen::stl::vector<uint64_t> m_compatible;
			limen::stl::vector<uint64_t> m_domain, m_baseline; // by cell and word
			limen::stl::vector<uint32_t> m_count; // by cell: the tiles that it may be
			limen::stl::vector<double> m_sum, m_sumLog;
			limen::stl::vector<size_t> m_stack;
			limen::stl::vector<uint8_t> m_queued;
			uint64_t m_state = 1;
			uint32_t m_attempt = 0;
			bool m_contradiction = false;
		};
	}
}
