// a generated world's sky through its day, `test Sky`
#include <limen/engine/procgen/sky.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

TEST(Sky_TheSunIsOverheadAtNoonAndUnderTheGroundAtMidnightWhereTheMoonIsUp, {
	const auto noon = limen::procgen::skyAt( 12.0f ), midnight = limen::procgen::skyAt( 0.0f );
	EXPECT_TRUE( noon.sun.y > 0.9f ); EXPECT_TRUE( noon.sunPower > 0.8f ); EXPECT_TRUE( noon.moonPower == 0.0f );
	EXPECT_TRUE( midnight.sun.y < -0.9f ); EXPECT_TRUE( midnight.sunPower == 0.0f ); EXPECT_TRUE( midnight.moon.y > 0.9f ); EXPECT_TRUE( midnight.moonPower > 0.0f );
	EXPECT_TRUE( limen::procgen::skyAt( 6.0f ).sun.x > 0.9f ); EXPECT_TRUE( limen::procgen::skyAt( 18.0f ).sun.x < -0.9f );
})

TEST(Sky_TheDayIsBrighterThanTheNightAndTheNextDayIsTheSame, {
	const auto noon = limen::procgen::skyAt( 12.0f ), midnight = limen::procgen::skyAt( 0.0f ), next = limen::procgen::skyAt( 36.0f );
	EXPECT_TRUE( noon.top.z > midnight.top.z * 4.0f ); EXPECT_TRUE( noon.ambient.x > midnight.ambient.x * 3.0f );
	EXPECT_TRUE( std::abs( next.top.z - noon.top.z ) < 0.001f ); EXPECT_TRUE( std::abs( next.sun.y - noon.sun.y ) < 0.001f );
	EXPECT_TRUE( limen::procgen::skyAt( 18.0f ).bottom.x > limen::procgen::skyAt( 18.0f ).bottom.z );
})

TEST(Sky_TheCubeMapHasTheSunWhereTheSunIs, {
	auto sky = limen::procgen::skyAt( 12.0f );
	sky.sun = { 0.0f, 1.0f, 0.0f }; // straight up
	limen::stl::vector<uint8_t> pixels;
	limen::procgen::paintSky( 32, sky, pixels );
	EXPECT_EQ( pixels.size(), size_t( 32 * 32 * 6 * 4 ) );
	const size_t centre = ( ( 2 * 32 + 16 ) * 32 + 16 ) * 4, edge = ( ( 2 * 32 + 1 ) * 32 + 1 ) * 4;
	EXPECT_TRUE( pixels[centre] > 240 && pixels[centre + 2] > 200 );
	EXPECT_TRUE( pixels[edge + 2] > pixels[edge] );
})
