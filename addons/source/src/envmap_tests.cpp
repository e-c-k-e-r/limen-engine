// What a Source material's environment map makes of a PBR one (`test Envmap`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/envmap.h>
#include <limen/utils/tests/tests.h>

TEST(Envmap_TheTintIsTheMeanOfTheNumbers, {
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[.25 .25 .25]" ), 0.25f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[0.5 0.25 0]" ), 0.25f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "0.4" ), 0.4f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "{51 51 51}" ), 0.2f ); // of 255
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[4 4 4]" ), 1.0f ); // over 1 is held there
})

TEST(Envmap_NothingToReadIsSourcesDefault, {
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "" ), 1.0f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "env_cubemap" ), 1.0f );
})

TEST(Envmap_AMaterialIsGlossierAndMoreMetallicAndNeverLess, {
	auto car = ext::valve::envmapMaterial( 0.25f, 0.35f, 2.0f, 1.0f, 0.0f );
	EXPECT_FLOAT_EQ( car.roughness, 0.35f ); EXPECT_FLOAT_EQ( car.metallic, 0.5f );
	auto mirror = ext::valve::envmapMaterial( 0.25f, 0.35f, 2.0f, 0.05f, 0.9f );
	EXPECT_FLOAT_EQ( mirror.roughness, 0.05f ); EXPECT_FLOAT_EQ( mirror.metallic, 0.9f );
	EXPECT_FLOAT_EQ( ext::valve::envmapMaterial( 1.0f, 0.35f, 2.0f, 1.0f, 0.0f ).metallic, 1.0f );
	EXPECT_FLOAT_EQ( ext::valve::envmapMaterial( 0.0f, 0.35f, 2.0f, 1.0f, 0.0f ).metallic, 0.0f );
})
#endif
