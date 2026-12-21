// ambient probes: a colour per cube face, +x -x +y -y +z -z
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

namespace pod {
	struct UF_API AmbientProbes {
		struct Probe {
			pod::Vector3f position = {};
			pod::Vector3f cube[6] = {};
		};
		uf::stl::vector<Probe> probes;
		uf::stl::vector<uint32_t> owners;
		float cell = 4.0f;
		uf::stl::unordered_map<uint64_t, uf::stl::vector<uint32_t>> grid;

		void add( const pod::Vector3f& position, const pod::Vector3f* cube, uint32_t owner = 0 ) {
			const uint32_t index = (uint32_t) probes.size();
			owners.resize( index, 0 );
			owners.push_back( owner );
			auto& probe = probes.emplace_back();
			probe.position = position;
			for ( size_t i = 0; i < 6; ++i ) probe.cube[i] = cube[i];
			grid[key( position )].push_back( index );
		}
		bool empty() const { return probes.empty(); }
		void clear() { probes.clear(); owners.clear(); grid.clear(); }
		uint32_t ownerOf( size_t index ) const { return index < owners.size() ? owners[index] : 0; }
		size_t count( uint32_t owner ) const { size_t n = 0; for ( size_t i = 0; i < probes.size(); ++i ) n += ownerOf( i ) == owner; return n; }
		// returns how many were removed; later probes move so the grid is rebuilt
		size_t remove( uint32_t owner ) {
			if ( owner == 0 ) return 0;
			const size_t gone = count( owner );
			if ( gone == 0 ) return 0;
			uf::stl::vector<Probe> remaining; uf::stl::vector<uint32_t> remainingOwners;
			remaining.reserve( probes.size() - gone ); remainingOwners.reserve( probes.size() - gone );
			for ( size_t i = 0; i < probes.size(); ++i ) {
				if ( ownerOf( i ) == owner ) continue;
				remaining.emplace_back( probes[i] ); remainingOwners.emplace_back( ownerOf( i ) );
			}
			probes = std::move( remaining ); owners = std::move( remainingOwners );
			grid.clear();
			for ( uint32_t i = 0; i < (uint32_t) probes.size(); ++i ) grid[key( probes[i].position )].push_back( i );
			return gone;
		}
		// ambient light about a place: probes within `radius`, nearer count more; false if none
		bool sample( const pod::Vector3f& position, pod::Vector3f* cube, float radius = 4.0f ) const;

		uint64_t key( const pod::Vector3f& position ) const { return key( cellOf( position.x ), cellOf( position.y ), cellOf( position.z ) ); }
		int64_t cellOf( float v ) const { return (int64_t) std::floor( v / cell ); }
		static uint64_t key( int64_t x, int64_t y, int64_t z ) { return ( (uint64_t) ( x + 1048576 ) & 0x1FFFFF ) | ( ( (uint64_t) ( y + 1048576 ) & 0x1FFFFF ) << 21 ) | ( ( (uint64_t) ( z + 1048576 ) & 0x1FFFFF ) << 42 ); }
	};
}
