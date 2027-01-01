// Source's envmap term as a material's tinted reflection (`test Envmap`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/envmap.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

TEST(Envmap_LightmappedGenericsTintIsAsItIsAndTheModelsIsSRGB, {
	const auto world = ext::valve::envmapOf( "lightmappedgeneric", "[.20 .30 .35]", 0.0f );
	EXPECT_FLOAT_EQ( world.tint[0], 0.20f ); EXPECT_FLOAT_EQ( world.tint[2], 0.35f );
	const auto glass = ext::valve::envmapOf( "refract", "[.71 .79 .85]", 1.0f );
	EXPECT_NEAR( glass.tint[0], std::pow( 0.71f, 2.2f ), 1e-5f );
	EXPECT_FLOAT_EQ( glass.contrast, 1.0f );
	EXPECT_NEAR( ext::valve::envmapOf( "vertexlitgeneric", "{128 128 128}", 0.0f ).tint[1], std::pow( 128.0f / 255.0f, 2.2f ), 1e-5f );
})

TEST(Envmap_NothingToReadIsSourcesDefault, {
	const auto none = ext::valve::envmapOf( "lightmappedgeneric", "", 0.0f );
	EXPECT_FLOAT_EQ( none.tint[0], 1.0f ); EXPECT_FLOAT_EQ( none.tint[1], 1.0f ); EXPECT_FLOAT_EQ( none.tint[2], 1.0f );
	EXPECT_FLOAT_EQ( none.contrast, 0.0f );
	EXPECT_FLOAT_EQ( ext::valve::envmapOf( "refract", "[.5 .5]", 4.0f ).tint[0], 1.0f ); // (two numbers: not a colour)
	EXPECT_FLOAT_EQ( ext::valve::envmapOf( "refract", "", 4.0f ).contrast, 1.0f ); // (squared at most)
})
#endif
