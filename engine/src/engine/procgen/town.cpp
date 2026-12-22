#include <limen/engine/procgen/town.h>
#include <limen/engine/procgen/wfc.h>

#include <algorithm>

namespace {
	// sides of a plot: grass, a road, and the street side of a house (the side of it that a road across from it faces)
	enum : uint32_t { G = 1, R = 2, S = 3 };

	struct Set {
		limen::wfc::TileSet tiles;
		limen::stl::vector<limen::stl::string> kind; // by tile
		void add( const char* name, float weight, uint32_t px, uint32_t nx, uint32_t pz, uint32_t nz, bool turns ) {
			const uint32_t tile = tiles.add( name, weight, px, nx, G, G, pz, nz );
			if ( turns ) tiles.rotated( tile );
			kind.resize( tiles.tiles.size(), name );
		}
	};
	Set make() {
		Set set;
		//        name          weight  +x  -x  +z  -z
		set.add( "grass",       10.0f,   G,  G,  G,  G, false );
		set.add( "tree",        2.0f,   G,  G,  G,  G, false );
		set.add( "house",       0.5f,   G,  G,  S,  G, true );
		set.add( "shop",        0.1f,   G,  G,  S,  G, true );
		set.add( "road",        0.5f,   R,  R,  G,  G, true );
		set.add( "road_front",  0.45f,   R,  R,  S,  G, true );
		set.add( "road_corner", 0.12f,   R,  G,  R,  G, true );
		set.add( "road_t",      0.08f,   R,  R,  R,  G, true );
		set.add( "road_cross",  0.05f,  R,  R,  R,  R, false );
		set.add( "road_plaza",  0.0f,   R,  R,  R,  R, false ); // pinned in the middle, and nowhere else
		set.add( "road_end",    0.03f,  R,  G,  G,  G, true );
		return set;
	}

	// the road plots that are joined to the one at `start`
	limen::stl::vector<uint8_t> reachedFrom( const limen::procgen::Town& town, size_t start ) {
		const int32_t w = town.width, d = town.depth;
		limen::stl::vector<uint8_t> seen( town.plots.size(), 0 );
		limen::stl::vector<size_t> stack;
		if ( start < town.plots.size() && town.plots[start].road() ) { stack.emplace_back( start ); seen[start] = 1; }
		while ( !stack.empty() ) {
			const size_t at = stack.back(); stack.pop_back();
			const int32_t x = int32_t( at % w ), z = int32_t( at / w );
			const int32_t around[4][2] = { { x + 1, z }, { x - 1, z }, { x, z + 1 }, { x, z - 1 } };
			for ( auto& n : around ) {
				if ( n[0] < 0 || n[0] >= w || n[1] < 0 || n[1] >= d ) continue;
				const size_t i = size_t( n[1] ) * w + n[0];
				if ( seen[i] || !town.plots[i].road() ) continue;
				seen[i] = 1; stack.emplace_back( i );
			}
		}
		return seen;
	}
}

size_t limen::procgen::Town::count( const limen::stl::string& kind ) const {
	size_t n = 0; for ( auto& plot : plots ) if ( plot.kind == kind ) ++n; return n;
}

bool limen::procgen::generate( const TownSettings& settings, Town& out ) {
	const Set set = make();
	const int32_t w = std::max<int32_t>( settings.width, 3 ), d = std::max<int32_t>( settings.depth, 3 );
	const uint32_t houses = settings.houses ? settings.houses : uint32_t( w * d / 24 );
	out = Town(); out.settings = settings; out.width = w; out.depth = d;
	for ( uint32_t attempt = 0; attempt < std::max<uint32_t>( settings.tries, 1 ); ++attempt ) {
		// a road not joined to the ones across the middle is regenerated
		limen::stl::vector<uint8_t> banned( size_t( w ) * d, 0 );
		limen::stl::vector<uint32_t> others;
		for ( uint32_t t = 0; t < set.tiles.tiles.size(); ++t ) if ( set.kind[t].compare( 0, 4, "road" ) != 0 ) others.emplace_back( t );
		for ( uint32_t round = 0; round < 24; ++round ) {
			limen::wfc::Settings wfc; wfc.width = w; wfc.depth = d; wfc.height = 1; wfc.seed = ( settings.seed + attempt * 0x9E3779B97F4A7C15ull ) ^ round;
			limen::wfc::Solver solver( set.tiles, wfc );
			// roads across the middle, along x on the middle row and z on the middle column
			limen::stl::vector<uint32_t> along, across;
			for ( uint32_t t = 0; t < set.tiles.tiles.size(); ++t ) {
				const auto& s = set.tiles.tiles[t].sockets;
				if ( s[limen::wfc::PX] == R && s[limen::wfc::NX] == R ) along.emplace_back( t );
				if ( s[limen::wfc::PZ] == R && s[limen::wfc::NZ] == R ) across.emplace_back( t );
			}
			bool pinned = true;
			for ( int32_t x = 0; x < w && pinned; ++x ) pinned = solver.allow( x, 0, d / 2, along );
			for ( int32_t z = 0; z < d && pinned; ++z ) pinned = solver.allow( w / 2, 0, z, across );
			for ( uint32_t t = 0; t < set.tiles.tiles.size() && pinned; ++t ) if ( set.kind[t] == "road_plaza" ) pinned = solver.fix( w / 2, 0, d / 2, t );
			for ( int32_t z = 0; z < d && pinned; ++z ) for ( int32_t x = 0; x < w && pinned; ++x ) if ( banned[size_t( z ) * w + x] ) pinned = solver.allow( x, 0, z, others );
			out.tried = attempt + 1; out.seed = wfc.seed;
			if ( !pinned || !solver.run() ) break;
			out.plots.assign( size_t( w ) * d, Plot{} );
			for ( int32_t z = 0; z < d; ++z ) for ( int32_t x = 0; x < w; ++x ) {
				const int32_t t = solver.tile( x, 0, z );
				auto& plot = out.plots[size_t( z ) * w + x];
				plot.kind = set.kind[t]; plot.rotation = set.tiles.tiles[t].rotation;
			}
			const auto joined = reachedFrom( out, size_t( d / 2 ) * w + w / 2 );
			bool all = true;
			for ( size_t i = 0; i < out.plots.size(); ++i ) if ( out.plots[i].road() && !joined[i] ) { banned[i] = 1; all = false; }
			if ( !all ) continue;
			if ( out.count( "house" ) >= houses ) return true;
			break;
		}
	}
	return false;
}
