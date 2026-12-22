// What a Source water material gives a PBR one (`test Water`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/water.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

TEST(Water_ALiquidIsWhatSourceTreatsAsWater, {
	EXPECT_TRUE( ext::valve::isWater( "water", 0, false ) );
	EXPECT_TRUE( ext::valve::isWater( "lightmappedgeneric", 1, true ) );
	EXPECT_TRUE( ext::valve::isWater( "lightmappedgeneric", 1, false ) );
	EXPECT_FALSE( ext::valve::isWater( "lightmappedgeneric", 0, false ) );
	EXPECT_FALSE( ext::valve::isWater( "vertexlitgeneric", 0, false ) );
})

TEST(Water_ColoursAreOf255Or1, {
	float c[3];
	EXPECT_TRUE( ext::valve::colorOf( "{25 25 15}", c ) );
	EXPECT_NEAR( c[0], 25.0f / 255.0f, 1.0e-6f ); EXPECT_NEAR( c[2], 15.0f / 255.0f, 1.0e-6f );
	EXPECT_TRUE( ext::valve::colorOf( "[0.5 0.25 0]", c ) );
	EXPECT_NEAR( c[0], 0.5f, 1.0e-6f ); EXPECT_NEAR( c[1], 0.25f, 1.0e-6f ); EXPECT_NEAR( c[2], 0.0f, 1.0e-6f );
	EXPECT_FALSE( ext::valve::colorOf( "0.5", c ) );
	EXPECT_FALSE( ext::valve::colorOf( "", c ) );
})

TEST(Water_TheFogIsWhatTheLightBecomesAtItsEnd, {
	auto w = ext::valve::water( "", "{25 25 15}", 150.0f, true );
	EXPECT_NEAR( w.fogEnd, 3.81f, 1.0e-4f );
	EXPECT_NEAR( std::exp( -w.absorption[0] * w.fogEnd ), 25.0f / 255.0f, 1.0e-4f );
	EXPECT_NEAR( std::exp( -w.absorption[2] * w.fogEnd ), 15.0f / 255.0f, 1.0e-4f );
	EXPECT_TRUE( w.absorption[2] > w.absorption[0] );
	EXPECT_NEAR( w.tint[0], 1.0f, 1.0e-6f );
	auto tinted = ext::valve::water( "{20 42 39}", "{18 14 12}", 0.0f, false );
	EXPECT_NEAR( tinted.tint[1], 42.0f / 255.0f, 1.0e-6f );
	EXPECT_NEAR( tinted.fogEnd, 3.81f, 1.0e-4f );
	EXPECT_FALSE( tinted.above );
})
#endif
