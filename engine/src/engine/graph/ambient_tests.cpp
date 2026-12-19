// The ambient light an object is given (`test Ambient`)
#include <uf/engine/graph/graph.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/math/quant.h>
#include <algorithm>

#if !UF_ENV_DREAMCAST

TEST(Ambient_AnObjectTakesSixColoursFromItsNodesMetadata, {
	ext::json::Value metadata;
	for ( size_t i = 0; i < 6; ++i ) for ( size_t j = 0; j < 3; ++j ) metadata["ambient"][i][j] = 0.1f * (float) ( i + 1 ) + 0.01f * (float) j;
	pod::Instance::Object object;
	EXPECT_FLOAT_EQ( object.ambient[0].w, 0.0f ); // none until it is given
	EXPECT_TRUE( uf::graph::ambientFromMetadata( metadata, object ) );
	EXPECT_FLOAT_EQ( object.ambient[0].x, 0.1f );
	EXPECT_FLOAT_EQ( object.ambient[5].z, 0.62f );
	EXPECT_FLOAT_EQ( object.ambient[3].w, 1.0f );
})

TEST(Ambient_AGraphMadeBeforeTheKeyWasTheNodesOwnStillHasItsAmbient, {
	ext::json::Value metadata;
	for ( size_t i = 0; i < 6; ++i ) for ( size_t j = 0; j < 3; ++j ) metadata["valve"]["ambient"][i][j] = (float) i;
	pod::Instance::Object object;
	EXPECT_TRUE( uf::graph::ambientFromMetadata( metadata, object ) );
	EXPECT_FLOAT_EQ( object.ambient[4].y, 4.0f );
})

TEST(Ambient_WhatIsNotSixColoursIsNoAmbient, {
	pod::Instance::Object object;
	ext::json::Value none;
	EXPECT_FALSE( uf::graph::ambientFromMetadata( none, object ) );
	ext::json::Value few;
	for ( size_t i = 0; i < 5; ++i ) for ( size_t j = 0; j < 3; ++j ) few["ambient"][i][j] = 1.0f;
	EXPECT_FALSE( uf::graph::ambientFromMetadata( few, object ) );
	ext::json::Value short_;
	for ( size_t i = 0; i < 6; ++i ) short_["ambient"][i][0] = 1.0f; // a colour of one number
	EXPECT_FALSE( uf::graph::ambientFromMetadata( short_, object ) );
	EXPECT_FLOAT_EQ( object.ambient[0].w, 0.0f ); // and it was left as it was
})

namespace {
	// a probe whose six colours are all `light`
	void probe( pod::AmbientProbes& probes, float x, float y, float z, float light ) {
		pod::Vector3f cube[6];
		for ( auto& c : cube ) c = { light, light * 0.5f, light * 0.25f };
		probes.add( { x, y, z }, cube );
	}
}

TEST(Ambient_TheLightAboutAPlaceIsThatOfTheProbesNearIt, {
	pod::AmbientProbes probes;
	pod::Vector3f cube[6];
	EXPECT_FALSE( probes.sample( { 0, 0, 0 }, cube ) ); // none

	probe( probes, 0, 0, 0, 1.0f );
	probe( probes, 1, 0, 0, 3.0f );
	probe( probes, 50, 0, 0, 9.0f ); // far, in another cell
	// at the first: it counts most, the second a little, the far one not at all
	EXPECT_TRUE( probes.sample( { 0, 0, 0 }, cube ) );
	EXPECT_GT( cube[0].x, 1.0f ); EXPECT_LT( cube[0].x, 2.0f );
	EXPECT_NEAR( cube[0].y, cube[0].x * 0.5f, 1.0e-4f );
	// halfway between the two: the mean
	EXPECT_TRUE( probes.sample( { 0.5f, 0, 0 }, cube ) );
	EXPECT_NEAR( cube[4].x, 2.0f, 1.0e-4f );
	// by the far one it is that one's
	EXPECT_TRUE( probes.sample( { 50, 0.5f, 0 }, cube ) );
	EXPECT_NEAR( cube[2].x, 9.0f, 1.0e-4f );
	// and a place with none within reach has none
	EXPECT_FALSE( probes.sample( { 20, 0, 0 }, cube ) );
	EXPECT_FALSE( probes.sample( { 0, 3.0f, 0 }, cube, 2.0f ) ); // 3 metres off, 2 asked for
	EXPECT_TRUE( probes.sample( { 0, -3.0f, 0 }, cube, 4.0f ) );
})

TEST(Ambient_AnObjectThatMovesTakesTheLightOfWhereItGoes, {
	pod::AmbientProbes probes;
	probe( probes, 0, 0, 0, 1.0f );
	probe( probes, 10, 0, 0, 5.0f );
	pod::Instance::Object object;
	pod::Vector3f at = {};
	bool valid = false;

	// the first time it is always given
	EXPECT_TRUE( uf::graph::followAmbient( probes, { 0, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 1.0f, 1.0e-4f );
	EXPECT_FLOAT_EQ( object.ambient[0].w, 1.0f );
	// a little way is not: it keeps what it has
	EXPECT_FALSE( uf::graph::followAmbient( probes, { 0.3f, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 1.0f, 1.0e-4f );
	// far enough is
	EXPECT_TRUE( uf::graph::followAmbient( probes, { 10, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 5.0f, 1.0e-4f );
	EXPECT_NEAR( at.x, 10.0f, 1.0e-5f );
	EXPECT_FALSE( uf::graph::followAmbient( probes, { 100, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 5.0f, 1.0e-4f );
	pod::AmbientProbes none;
	pod::Instance::Object other;
	bool otherValid = false;
	EXPECT_FALSE( uf::graph::followAmbient( none, { 0, 0, 0 }, at, otherValid, other ) );
	EXPECT_FLOAT_EQ( other.ambient[0].w, 0.0f );
})

TEST(Ambient_TheProbesOfAnOwnerAreTakenAwayAndTheOthersAreStillFoundWhereTheyAre, {
	pod::AmbientProbes probes;
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	probes.add( { 100, 0, 0 }, cube, 7 );
	probes.add( { 2, 0, 0 }, cube, 8 );
	probes.add( { 103, 0, 0 }, cube, 7 );
	probes.add( { 40, 0, 0 }, cube ); // nobody's
	probes.add( { -60, 0, 0 }, cube, 8 );
	EXPECT_EQ( probes.count( 7 ), size_t(2) );
	EXPECT_EQ( probes.count( 8 ), size_t(2) );
	EXPECT_EQ( probes.count( 0 ), size_t(1) );

	EXPECT_EQ( probes.remove( 7 ), size_t(2) );
	EXPECT_EQ( probes.probes.size(), size_t(3) );
	EXPECT_EQ( probes.owners.size(), size_t(3) );
	EXPECT_FALSE( probes.sample( { 100, 0, 0 }, cube ) ); // what was there is not
	EXPECT_TRUE( probes.sample( { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { -60, 0, 0 }, cube ) );
	size_t indexed = 0;
	for ( auto& pair : probes.grid ) for ( uint32_t index : pair.second ) { EXPECT_TRUE( index < probes.probes.size() ); ++indexed; }
	EXPECT_EQ( indexed, size_t(3) );
	// nothing is taken for nobody, or for an owner that has none
	EXPECT_EQ( probes.remove( 0 ), size_t(0) );
	EXPECT_EQ( probes.remove( 7 ), size_t(0) );
	EXPECT_EQ( probes.probes.size(), size_t(3) );
	EXPECT_EQ( probes.remove( 8 ), size_t(2) );
	EXPECT_EQ( probes.probes.size(), size_t(1) );
})

TEST(Ambient_WhatIsSavedOfAGraphIsItsOwnProbesAndNotTheScenes, {
	pod::AmbientProbes probes;
	probe( probes, 1, 0, 0, 1.0f );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 3, 3, 3 };
	probes.add( { 50, 0, 0 }, cube, 4 );
	probes.add( { 60, 0, 0 }, cube, 5 );
	probes.add( { 70, 0, 0 }, cube, 4 );

	uf::stl::vector<uint8_t> blob;
	EXPECT_TRUE( uf::graph::packAmbientProbes( probes, blob, 4 ) );
	EXPECT_EQ( blob.size(), (size_t) ( 2 * 84 ) );
	EXPECT_TRUE( uf::graph::packAmbientProbes( probes, blob ) ); // 0: all of them
	EXPECT_EQ( blob.size(), (size_t) ( 4 * 84 ) );
	EXPECT_FALSE( uf::graph::packAmbientProbes( probes, blob, 9 ) ); // none

	EXPECT_TRUE( uf::graph::packAmbientProbes( probes, blob, 4 ) );
	pod::AmbientProbes back;
	EXPECT_TRUE( uf::graph::unpackAmbientProbes( blob, back, 12 ) );
	EXPECT_EQ( back.count( 12 ), size_t(2) );
	EXPECT_FLOAT_EQ( back.probes[1].position.x, 70.0f );
})

TEST(Ambient_TheProbesOfAGraphComeBackFromWhatIsSavedOfThem, {
	pod::AmbientProbes probes;
	probe( probes, 1, 2, 3, 0.5f );
	probe( probes, -4, 5, 6, 2.5f );
	uf::stl::vector<uint8_t> blob;
	EXPECT_TRUE( uf::graph::packAmbientProbes( probes, blob ) );
	EXPECT_EQ( blob.size(), (size_t) ( 2 * 84 ) );

	pod::AmbientProbes back;
	EXPECT_TRUE( uf::graph::unpackAmbientProbes( blob, back ) );
	EXPECT_EQ( back.probes.size(), (size_t) 2 );
	EXPECT_FLOAT_EQ( back.probes[1].position.x, -4.0f );
	EXPECT_FLOAT_EQ( back.probes[1].cube[3].x, 2.5f );
	pod::Vector3f cube[6];
	EXPECT_TRUE( back.sample( { 1, 2, 3 }, cube ) ); // they are in the grid again
	EXPECT_NEAR( cube[0].x, 0.5f, 0.05f );

	// what is not whole is not taken, and nothing is nothing
	blob.pop_back();
	pod::AmbientProbes torn;
	EXPECT_FALSE( uf::graph::unpackAmbientProbes( blob, torn ) );
	EXPECT_TRUE( torn.empty() );
	EXPECT_FALSE( uf::graph::packAmbientProbes( pod::AmbientProbes{}, blob ) );
})
TEST(Ambient_ABakedFloorAndCeilingLightTheSidesOfTheProbeThatFaceThem, {
	uf::graph::AmbientBake bake;
	const pod::Vector3f red = { 1, 0, 0 }, blue = { 0, 0, 1 };
	bake.add( { 1, 0.1f, 1 }, { 0, 1, 0 }, 2.0f, red ); // a floor, facing up
	bake.add( { 1, 2.0f, 1 }, { 0, -1, 0 }, 2.0f, blue ); // a ceiling over it, facing down
	bake.add( { 30, 1, 1 }, { 1, 0, 0 }, 1.0f, red ); // a wall far off: a probe of its own
	pod::AmbientProbes probes;
	EXPECT_EQ( bake.into( probes, 7 ), (size_t) 2 );
	EXPECT_EQ( probes.count( 7 ), (size_t) 2 );
	pod::Vector3f cube[6];
	EXPECT_TRUE( probes.sample( { 1, 1, 1 }, cube ) );
	EXPECT_FLOAT_EQ( cube[3].x, 1.0f ); EXPECT_FLOAT_EQ( cube[3].z, 0.0f ); // -y: the floor's
	EXPECT_FLOAT_EQ( cube[2].z, 1.0f ); EXPECT_FLOAT_EQ( cube[2].x, 0.0f ); // +y: the ceiling's
	EXPECT_FLOAT_EQ( cube[0].x, 0.5f ); EXPECT_FLOAT_EQ( cube[0].z, 0.5f ); // what nothing faced: their mean
})

#endif

// an object's cube reads back as it was set, whichever way the platform keeps it (RGBE on the Dreamcast: to a 255th of its brightest channel)
TEST(Ambient_ACubeReadsBackAsItWasSet, {
	pod::Instance::Object object;
	pod::Vector3f cube[6];
	EXPECT_FALSE( uf::graph::ambientOf( object, cube ) );
	const pod::Vector3f set[6] = { { 0.1f, 0.2f, 0.3f }, { 2.0f, 1.0f, 0.5f }, { 0, 0, 0.05f }, { 7.5f, 7.5f, 7.5f }, { 0.01f, 0.5f, 1.0f }, { 1, 0, 0 } };
	uf::graph::setAmbient( object, set );
	EXPECT_TRUE( uf::graph::ambientOf( object, cube ) );
	for ( size_t i = 0; i < 6; ++i ) {
		const float most = std::max( { set[i].x, set[i].y, set[i].z } );
		EXPECT_NEAR( cube[i].x, set[i].x, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( cube[i].y, set[i].y, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( cube[i].z, set[i].z, most / 255.0f + 1.0e-6f );
	}
	// RGBE itself, on every platform
	for ( const auto& c : set ) {
		const pod::Vector3f back = uf::quant::decodeRGBE( uf::quant::encodeRGBE( c ) );
		const float most = std::max( { c.x, c.y, c.z } );
		EXPECT_NEAR( back.x, c.x, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( back.y, c.y, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( back.z, c.z, most / 255.0f + 1.0e-6f );
	}
	EXPECT_EQ( uf::quant::encodeRGBE( { 0, 0, 0 } ), 0u );
})

// a graph's probes are beside it; an export's (a pack's or a folder's graph.*) beside the export, where its source's bake left them, not in it
TEST(Ambient_ProbesOfAnExportAreItsSources, {
	pod::Graph graph;
	for ( const auto& [ name, probes ] : { std::pair<const char*, const char*>{ "scene://zz/room.geom", "scene://zz/room.probes" }, { "scene://zz/room.pack/graph.json", "scene://zz/room.probes" },
		{ "scene://zz/room/graph.json", "scene://zz/room.probes" }, { "scene://zz/world.shapes", "scene://zz/world.probes" } } ) {
		graph.name = name;
		EXPECT_EQ( uf::graph::probesOf( graph ), uf::stl::string( probes ) );
	}
})
