// tiles that fit one another, solved into a grid, `test Wfc`
#include <uf/engine/procgen/wfc.h>
#include <uf/utils/tests/tests.h>

namespace {
	enum { GRASS = 1, ROAD = 2, WALL = 3 };
	// grass, roads along x and z, a crossing, and a house
	uf::wfc::TileSet town() {
		uf::wfc::TileSet set;
		set.add( "grass", 4.0f, GRASS, GRASS, 0, 0, GRASS, GRASS );
		const uint32_t straight = set.add( "road", 2.0f, ROAD, ROAD, 0, 0, GRASS, GRASS ); set.rotated( straight );
		set.add( "crossing", 0.5f, ROAD, ROAD, 0, 0, ROAD, ROAD );
		set.add( "house", 1.0f, GRASS, GRASS, 0, 0, GRASS, GRASS );
		return set;
	}
	bool valid( const uf::wfc::TileSet& set, uf::wfc::Solver& solver, int32_t w, int32_t d ) {
		for ( int32_t z = 0; z < d; ++z ) for ( int32_t x = 0; x < w; ++x ) {
			const int32_t t = solver.tile( x, 0, z );
			if ( t < 0 ) return false;
			if ( x + 1 < w && !set.fits( t, uf::wfc::PX, solver.tile( x + 1, 0, z ) ) ) return false;
			if ( z + 1 < d && !set.fits( t, uf::wfc::PZ, solver.tile( x, 0, z + 1 ) ) ) return false;
		}
		return true;
	}
}

TEST(Wfc_ATileTurnedIsATileOfItsOwnUnlessItIsTheSameAsOneThatIs, {
	uf::wfc::TileSet set;
	const uint32_t road = set.add( "road", 1.0f, ROAD, ROAD, 0, 0, GRASS, GRASS );
	EXPECT_EQ( set.rotated( road ).size(), size_t( 1 ) ); // turned twice it is the road again
	EXPECT_EQ( set.tiles.size(), size_t( 2 ) );
	EXPECT_EQ( set.tiles[1].sockets[uf::wfc::PZ], (uint32_t) ROAD ); EXPECT_EQ( set.tiles[1].sockets[uf::wfc::PX], (uint32_t) GRASS );
	EXPECT_EQ( (int) set.tiles[1].rotation, 1 );
	const uint32_t corner = set.add( "corner", 1.0f, ROAD, GRASS, 0, 0, ROAD, GRASS );
	EXPECT_EQ( set.rotated( corner ).size(), size_t( 3 ) );
	const uint32_t open = set.add( "open", 1.0f, GRASS, GRASS, 0, 0, GRASS, GRASS );
	EXPECT_EQ( set.rotated( open ).size(), size_t( 0 ) );
	EXPECT_TRUE( set.fits( road, uf::wfc::PX, road ) ); EXPECT_FALSE( set.fits( road, uf::wfc::PX, 1 ) );
})

TEST(Wfc_EveryCellGetsATileThatFitsItsNeighboursWhateverTheSeed, {
	const auto set = town();
	for ( uint64_t seed = 1; seed <= 20; ++seed ) {
		uf::wfc::Settings settings; settings.width = 14; settings.depth = 11; settings.seed = seed;
		uf::wfc::Solver solver( set, settings );
		EXPECT_TRUE( solver.run() );
		EXPECT_TRUE( valid( set, solver, 14, 11 ) );
	}
})

TEST(Wfc_TheSameSeedMakesTheSameGridAndAnotherMakesAnother, {
	const auto set = town();
	auto make = [&]( uint64_t seed ) {
		uf::wfc::Settings settings; settings.width = 16; settings.depth = 16; settings.seed = seed;
		uf::wfc::Solver solver( set, settings ); solver.run();
		uf::stl::vector<int32_t> out; for ( int32_t z = 0; z < 16; ++z ) for ( int32_t x = 0; x < 16; ++x ) out.emplace_back( solver.tile( x, 0, z ) );
		return out;
	};
	EXPECT_TRUE( make( 7 ) == make( 7 ) );
	EXPECT_FALSE( make( 7 ) == make( 8 ) );
})

TEST(Wfc_WhatIsFixedStaysAndWhatItForcesAroundItFollows, {
	const auto set = town();
	uf::wfc::Settings settings; settings.width = 9; settings.depth = 9; settings.seed = 3;
	uf::wfc::Solver solver( set, settings );
	const uint32_t crossing = 4;
	EXPECT_EQ( set.tiles[3].name, uf::stl::string( "crossing" ) );
	EXPECT_TRUE( solver.fix( 4, 0, 4, 3 ) );
	EXPECT_EQ( solver.options( 5, 0, 4 ) <= 2, true );
	EXPECT_TRUE( solver.run() );
	EXPECT_EQ( solver.tile( 4, 0, 4 ), 3 );
	EXPECT_TRUE( valid( set, solver, 9, 9 ) );
	(void) crossing;
	uf::wfc::Solver row( set, settings );
	for ( int32_t x = 0; x < 9; ++x ) EXPECT_TRUE( row.allow( x, 0, 4, { 1, 3 } ) );
	EXPECT_TRUE( row.run() );
	for ( int32_t x = 0; x < 9; ++x ) { const int32_t t = row.tile( x, 0, 4 ); EXPECT_TRUE( t == 1 || t == 3 ); }
	EXPECT_TRUE( valid( set, row, 9, 9 ) );
})

TEST(Wfc_AnImpossibleFixIsRefusedAndLeavesTheGridAsItWas, {
	const auto set = town();
	uf::wfc::Settings settings; settings.width = 5; settings.depth = 5;
	uf::wfc::Solver solver( set, settings );
	EXPECT_TRUE( solver.fix( 2, 0, 2, 1 ) ); // a road along x
	const uint32_t before = solver.options( 3, 0, 2 );
	EXPECT_FALSE( solver.fix( 3, 0, 2, 0 ) ); // grass where the road goes on
	EXPECT_EQ( solver.options( 3, 0, 2 ), before );
	EXPECT_FALSE( solver.fix( 9, 0, 9, 0 ) ); // not in the grid
	EXPECT_TRUE( solver.run() );
	uf::wfc::Settings few = settings; few.attempts = 4;
	uf::wfc::TileSet two; two.add( "a", 1.0f, 1, 1, 0, 0, 1, 1 ); two.add( "b", 1.0f, 2, 2, 0, 0, 2, 2 ); // a and b cannot be side by side
	uf::wfc::Solver apart( two, few );
	EXPECT_TRUE( apart.fix( 0, 0, 0, 0 ) );
	EXPECT_FALSE( apart.fix( 1, 0, 0, 1 ) );
	EXPECT_TRUE( apart.run() );
	for ( int32_t x = 0; x < 5; ++x ) EXPECT_EQ( apart.tile( x, 0, 0 ), 0 ); // all of it is a: the only that fits
})
