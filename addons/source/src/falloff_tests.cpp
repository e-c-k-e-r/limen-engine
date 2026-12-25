// How a Source light falls off (`test Falloff`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/falloff.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

TEST(Falloff_TheEditorsDefaultIsTheEnginesOwn, {
	EXPECT_FALSE( ext::valve::lightFalloff( 0, 0, 1, 0, 0 ).keyed );
	EXPECT_FALSE( ext::valve::lightFalloff( 0, 0, 0, 0, 0 ).keyed );
})

TEST(Falloff_TheBrightnessIsTheOneAtAHundredUnits, {
	const auto linear = ext::valve::lightFalloff( 0, 1, 0, 0, 0 );
	EXPECT_TRUE( linear.keyed );
	EXPECT_FLOAT_EQ( linear.scale, 100.0f );
	EXPECT_FLOAT_EQ( linear.scale / ( linear.constant + linear.linear * 100.0f + linear.quadratic * 10000.0f ), 1.0f ); // 1 at 100 units
	const auto mixed = ext::valve::lightFalloff( 1, 0.5f, 0.001f, 0, 0 );
	EXPECT_FLOAT_EQ( mixed.scale / ( mixed.constant + mixed.linear * 100.0f + mixed.quadratic * 10000.0f ), 1.0f );
})

TEST(Falloff_TheDistancesGiveHalfAndNearlyNothing, {
	const auto falloff = ext::valve::lightFalloff( 0, 0, 0, 100, 400 );
	EXPECT_TRUE( falloff.keyed );
	auto at = [&]( const ext::valve::LightFalloff& f, float d ) { return 1.0f / ( f.constant + f.linear * d + f.quadratic * d * d ); };
	EXPECT_TRUE( std::abs( at( falloff, 100 ) - 0.5f ) < 0.001f );
	EXPECT_TRUE( at( falloff, 0 ) >= at( falloff, 50 ) && at( falloff, 50 ) > at( falloff, 100 ) && at( falloff, 100 ) > at( falloff, 400 ) && at( falloff, 400 ) > 0.0f );
	const auto fixed = ext::valve::lightFalloff( 0, 0, 0, 100, 50 );
	const auto twice = ext::valve::lightFalloff( 0, 0, 0, 100, 200 );
	EXPECT_FLOAT_EQ( fixed.quadratic, twice.quadratic ); EXPECT_FLOAT_EQ( fixed.constant, twice.constant );
})

TEST(Falloff_TheRangeIsWhereItIsUnderTheCutoff, {
	const auto falloff = ext::valve::lightFalloff( 0, 0, 0, 100, 400 );
	const float range = ext::valve::lightRange( falloff, 1.0f / 256.0f, 10000.0f );
	EXPECT_TRUE( range > 100.0f && range < 10000.0f );
	EXPECT_TRUE( std::abs( 1.0f / ( falloff.constant + falloff.linear * range + falloff.quadratic * range * range ) - 1.0f / 256.0f ) < 0.0005f );
	EXPECT_FLOAT_EQ( ext::valve::lightRange( ext::valve::lightFalloff( 1, 0, 0, 0, 0 ), 0.5f, 5000.0f ), 5000.0f ); // constant only: no range
})
#endif
