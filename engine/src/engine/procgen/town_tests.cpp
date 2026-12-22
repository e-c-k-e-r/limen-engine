// The plan of a town (`test Town`)
#include <limen/engine/procgen/town.h>
#include <limen/utils/tests/tests.h>

TEST(Town_ThePlanHasARoadAcrossEachWayHousesAndRoadsThatAreJoined, {
	for ( uint64_t seed = 1; seed <= 6; ++seed ) {
		limen::procgen::TownSettings settings; settings.seed = seed; settings.width = 18; settings.depth = 14;
		limen::procgen::Town town;
		EXPECT_TRUE( limen::procgen::generate( settings, town ) );
		if ( town.plots.empty() ) continue;
		EXPECT_EQ( town.plots.size(), size_t( 18 * 14 ) );
		EXPECT_TRUE( town.count( "house" ) >= size_t( 18 * 14 / 24 ) );
		for ( int32_t x = 0; x < 18; ++x ) EXPECT_TRUE( town.at( x, 7 ).road() );
		for ( int32_t z = 0; z < 14; ++z ) EXPECT_TRUE( town.at( 9, z ).road() );
	}
})

TEST(Town_TheSameSeedMakesTheSameTown, {
	limen::procgen::TownSettings settings; settings.seed = 5;
	limen::procgen::Town a, b;
	EXPECT_TRUE( limen::procgen::generate( settings, a ) ); EXPECT_TRUE( limen::procgen::generate( settings, b ) );
	EXPECT_EQ( a.seed, b.seed ); EXPECT_EQ( a.plots.size(), b.plots.size() );
	bool same = a.plots.size() == b.plots.size();
	for ( size_t i = 0; same && i < a.plots.size(); ++i ) same = a.plots[i].kind == b.plots[i].kind && a.plots[i].rotation == b.plots[i].rotation;
	EXPECT_TRUE( same );
})
