// an object's ambient light: `test Ambient`
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/math/quant.h>
#include <algorithm>

#if !LIMEN_ENV_DREAMCAST

namespace {
	// a node's draw overrides from its keys
	pod::Drawable::Overrides drawnAs( const ext::json::Value& keys ) {
		pod::Drawable::Overrides drawn;
		const auto described = limen::description::fromKeys( keys );
		limen::description::load( { described.get() }, pod::Drawable::Overrides::properties(), &drawn );
		return drawn;
	}
}
TEST(Ambient_AnObjectTakesSixColoursFromItsNodesDescription, {
	ext::json::Value keys;
	for ( size_t i = 0; i < 6; ++i ) for ( size_t j = 0; j < 3; ++j ) keys["ambient"][i][j] = 0.1f * (float) ( i + 1 ) + 0.01f * (float) j;
	const auto drawn = ::drawnAs( keys );
	EXPECT_EQ( drawn.ambient.size(), (size_t) 6 );
	if ( drawn.ambient.size() != 6 ) return;
	pod::Instance::Object object;
	EXPECT_FLOAT_EQ( object.ambient[0].w, 0.0f ); // none until it is given
	limen::graph::setAmbient( object, drawn.ambient.data() );
	EXPECT_FLOAT_EQ( object.ambient[0].x, 0.1f );
	EXPECT_FLOAT_EQ( object.ambient[5].z, 0.62f );
	EXPECT_FLOAT_EQ( object.ambient[3].w, 1.0f );
})

TEST(Ambient_WhatIsNotSixColoursIsNoAmbient, {
	EXPECT_TRUE( ::drawnAs( ext::json::Value() ).ambient.empty() );
	ext::json::Value few;
	for ( size_t i = 0; i < 5; ++i ) for ( size_t j = 0; j < 3; ++j ) few["ambient"][i][j] = 1.0f;
	EXPECT_EQ( ::drawnAs( few ).ambient.size(), (size_t) 5 ); // its object is given none: graphdetail::addObject takes six
})

namespace {
	// a probe whose six colours are all `light`
	void probe( pod::AmbientProbes& probes, float x, float y, float z, float light ) {
		pod::Vector3f cube[6];
		for ( auto& c : cube ) c = { light, light * 0.5f, light * 0.25f };
		limen::graph::ambient::add( probes, { x, y, z }, cube );
	}
}

TEST(Ambient_TheLightAboutAPlaceIsThatOfTheProbesNearIt, {
	pod::AmbientProbes probes;
	pod::Vector3f cube[6];
	EXPECT_FALSE( limen::graph::ambient::sample( probes, { 0, 0, 0 }, cube ) ); // none

	probe( probes, 0, 0, 0, 1.0f );
	probe( probes, 1, 0, 0, 3.0f );
	probe( probes, 50, 0, 0, 9.0f ); // far, in another cell
	// at the first: it counts most, the second a little, the far one not at all
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 0, 0, 0 }, cube ) );
	EXPECT_GT( cube[0].x, 1.0f ); EXPECT_LT( cube[0].x, 2.0f );
	EXPECT_NEAR( cube[0].y, cube[0].x * 0.5f, 1.0e-4f );
	// halfway between the two: the mean
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 0.5f, 0, 0 }, cube ) );
	EXPECT_NEAR( cube[4].x, 2.0f, 1.0e-4f );
	// by the far one it is that one's
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 50, 0.5f, 0 }, cube ) );
	EXPECT_NEAR( cube[2].x, 9.0f, 1.0e-4f );
	// and a place with none within reach has none
	EXPECT_FALSE( limen::graph::ambient::sample( probes, { 20, 0, 0 }, cube ) );
	EXPECT_FALSE( limen::graph::ambient::sample( probes, { 0, 3.0f, 0 }, cube, 2.0f ) ); // 3 metres off, 2 asked for
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 0, -3.0f, 0 }, cube, 4.0f ) );
})

TEST(Ambient_AnObjectThatMovesTakesTheLightOfWhereItGoes, {
	pod::AmbientProbes probes;
	probe( probes, 0, 0, 0, 1.0f );
	probe( probes, 10, 0, 0, 5.0f );
	pod::Instance::Object object;
	pod::Vector3f at = {};
	bool valid = false;

	// the first time it is always given
	EXPECT_TRUE( limen::graph::followAmbient( probes, { 0, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 1.0f, 1.0e-4f );
	EXPECT_FLOAT_EQ( object.ambient[0].w, 1.0f );
	// a little way is not: it keeps what it has
	EXPECT_FALSE( limen::graph::followAmbient( probes, { 0.3f, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 1.0f, 1.0e-4f );
	// far enough is
	EXPECT_TRUE( limen::graph::followAmbient( probes, { 10, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 5.0f, 1.0e-4f );
	EXPECT_NEAR( at.x, 10.0f, 1.0e-5f );
	EXPECT_FALSE( limen::graph::followAmbient( probes, { 100, 0, 0 }, at, valid, object ) );
	EXPECT_NEAR( object.ambient[0].x, 5.0f, 1.0e-4f );
	pod::AmbientProbes none;
	pod::Instance::Object other;
	bool otherValid = false;
	EXPECT_FALSE( limen::graph::followAmbient( none, { 0, 0, 0 }, at, otherValid, other ) );
	EXPECT_FLOAT_EQ( other.ambient[0].w, 0.0f );
})

// a mover's light eased into its new place's (Source's r_lightinterp 5): a step of the way a frame, there in the end; none at once
TEST(Ambient_AMoversLightIsEasedIntoItsNewPlaces, {
	pod::Vector3f now[6], to[6];
	for ( size_t c = 0; c < 6; ++c ) { now[c] = { 1, 1, 1 }; to[c] = { 5, 5, 5 }; }
	EXPECT_TRUE( limen::graph::easeAmbient( now, to, 5.0f, 1.0f / 60.0f ) );
	EXPECT_TRUE( now[0].x > 1.2f && now[0].x < 1.5f );
	bool easing = true;
	for ( int i = 0; i < 240 && easing; ++i ) easing = limen::graph::easeAmbient( now, to, 5.0f, 1.0f / 60.0f );
	EXPECT_FALSE( easing );
	EXPECT_NEAR( now[3].y, 5.0f, 1.0e-6f );
	for ( size_t c = 0; c < 6; ++c ) now[c] = { 1, 1, 1 };
	EXPECT_FALSE( limen::graph::easeAmbient( now, to, 0.0f, 1.0f / 60.0f ) ); // (none: at once)
	EXPECT_NEAR( now[0].z, 5.0f, 1.0e-6f );
})

TEST(Ambient_TheProbesOfAnOwnerAreTakenAwayAndTheOthersAreStillFoundWhereTheyAre, {
	pod::AmbientProbes probes;
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	limen::graph::ambient::add( probes, { 100, 0, 0 }, cube, 7 );
	limen::graph::ambient::add( probes, { 2, 0, 0 }, cube, 8 );
	limen::graph::ambient::add( probes, { 103, 0, 0 }, cube, 7 );
	limen::graph::ambient::add( probes, { 40, 0, 0 }, cube ); // nobody's
	limen::graph::ambient::add( probes, { -60, 0, 0 }, cube, 8 );
	EXPECT_EQ( limen::graph::ambient::count( probes, 7 ), size_t(2) );
	EXPECT_EQ( limen::graph::ambient::count( probes, 8 ), size_t(2) );
	EXPECT_EQ( limen::graph::ambient::count( probes, 0 ), size_t(1) );

	EXPECT_EQ( limen::graph::ambient::remove( probes, 7 ), size_t(2) );
	EXPECT_EQ( probes.probes.size(), size_t(3) );
	EXPECT_EQ( probes.owners.size(), size_t(3) );
	EXPECT_FALSE( limen::graph::ambient::sample( probes, { 100, 0, 0 }, cube ) ); // what was there is not
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { -60, 0, 0 }, cube ) );
	size_t indexed = 0;
	for ( auto& pair : probes.grid ) for ( uint32_t index : pair.second ) { EXPECT_TRUE( index < probes.probes.size() ); ++indexed; }
	EXPECT_EQ( indexed, size_t(3) );
	// nothing is taken for nobody, or for an owner that has none
	EXPECT_EQ( limen::graph::ambient::remove( probes, 0 ), size_t(0) );
	EXPECT_EQ( limen::graph::ambient::remove( probes, 7 ), size_t(0) );
	EXPECT_EQ( probes.probes.size(), size_t(3) );
	EXPECT_EQ( limen::graph::ambient::remove( probes, 8 ), size_t(2) );
	EXPECT_EQ( probes.probes.size(), size_t(1) );
})

TEST(Ambient_WhatIsSavedOfAGraphIsItsOwnProbesAndNotTheScenes, {
	pod::AmbientProbes probes;
	probe( probes, 1, 0, 0, 1.0f );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 3, 3, 3 };
	limen::graph::ambient::add( probes, { 50, 0, 0 }, cube, 4 );
	limen::graph::ambient::add( probes, { 60, 0, 0 }, cube, 5 );
	limen::graph::ambient::add( probes, { 70, 0, 0 }, cube, 4 );

	limen::stl::vector<uint8_t> blob;
	EXPECT_TRUE( limen::graph::packAmbientProbes( probes, blob, 4 ) );
	EXPECT_EQ( blob.size(), (size_t) ( 2 * 84 ) );
	EXPECT_TRUE( limen::graph::packAmbientProbes( probes, blob ) ); // 0: all of them
	EXPECT_EQ( blob.size(), (size_t) ( 4 * 84 ) );
	EXPECT_FALSE( limen::graph::packAmbientProbes( probes, blob, 9 ) ); // none

	EXPECT_TRUE( limen::graph::packAmbientProbes( probes, blob, 4 ) );
	pod::AmbientProbes back;
	EXPECT_TRUE( limen::graph::unpackAmbientProbes( blob, back, 12 ) );
	EXPECT_EQ( limen::graph::ambient::count( back, 12 ), size_t(2) );
	EXPECT_FLOAT_EQ( back.probes[1].position.x, 70.0f );
})

TEST(Ambient_TheProbesOfAGraphComeBackFromWhatIsSavedOfThem, {
	pod::AmbientProbes probes;
	probe( probes, 1, 2, 3, 0.5f );
	probe( probes, -4, 5, 6, 2.5f );
	limen::stl::vector<uint8_t> blob;
	EXPECT_TRUE( limen::graph::packAmbientProbes( probes, blob ) );
	EXPECT_EQ( blob.size(), (size_t) ( 2 * 84 ) );

	pod::AmbientProbes back;
	EXPECT_TRUE( limen::graph::unpackAmbientProbes( blob, back ) );
	EXPECT_EQ( back.probes.size(), (size_t) 2 );
	EXPECT_FLOAT_EQ( back.probes[1].position.x, -4.0f );
	EXPECT_FLOAT_EQ( back.probes[1].cube[3].x, 2.5f );
	pod::Vector3f cube[6];
	EXPECT_TRUE( limen::graph::ambient::sample( back, { 1, 2, 3 }, cube ) ); // they are in the grid again
	EXPECT_NEAR( cube[0].x, 0.5f, 0.05f );

	// what is not whole is not taken, and nothing is nothing
	blob.pop_back();
	pod::AmbientProbes torn;
	EXPECT_FALSE( limen::graph::unpackAmbientProbes( blob, torn ) );
	EXPECT_TRUE( limen::graph::ambient::empty( torn ) );
	EXPECT_FALSE( limen::graph::packAmbientProbes( pod::AmbientProbes{}, blob ) );
})
TEST(Ambient_ABakedFloorAndCeilingLightTheSidesOfTheProbeThatFaceThem, {
	limen::graph::AmbientBake bake;
	const pod::Vector3f red = { 1, 0, 0 }, blue = { 0, 0, 1 };
	bake.add( { 1, 0.1f, 1 }, { 0, 1, 0 }, 2.0f, red ); // a floor, facing up
	bake.add( { 1, 2.0f, 1 }, { 0, -1, 0 }, 2.0f, blue ); // a ceiling over it, facing down
	bake.add( { 30, 1, 1 }, { 1, 0, 0 }, 1.0f, red ); // a wall far off: a probe of its own
	pod::AmbientProbes probes;
	EXPECT_EQ( bake.into( probes, 7 ), (size_t) 2 );
	EXPECT_EQ( limen::graph::ambient::count( probes, 7 ), (size_t) 2 );
	pod::Vector3f cube[6];
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 1, 1, 1 }, cube ) );
	EXPECT_FLOAT_EQ( cube[3].x, 1.0f ); EXPECT_FLOAT_EQ( cube[3].z, 0.0f ); // -y: the floor's
	EXPECT_FLOAT_EQ( cube[2].z, 1.0f ); EXPECT_FLOAT_EQ( cube[2].x, 0.0f ); // +y: the ceiling's
	EXPECT_FLOAT_EQ( cube[0].x, 0.5f ); EXPECT_FLOAT_EQ( cube[0].z, 0.5f ); // what nothing faced: their mean
})

#endif

// an object's cube reads back as set; the Dreamcast keeps RGBE, good to a 255th of the brightest channel
TEST(Ambient_ACubeReadsBackAsItWasSet, {
	pod::Instance::Object object;
	pod::Vector3f cube[6];
	EXPECT_FALSE( limen::graph::ambientOf( object, cube ) );
	const pod::Vector3f set[6] = { { 0.1f, 0.2f, 0.3f }, { 2.0f, 1.0f, 0.5f }, { 0, 0, 0.05f }, { 7.5f, 7.5f, 7.5f }, { 0.01f, 0.5f, 1.0f }, { 1, 0, 0 } };
	limen::graph::setAmbient( object, set );
	EXPECT_TRUE( limen::graph::ambientOf( object, cube ) );
	for ( size_t i = 0; i < 6; ++i ) {
		const float most = std::max( { set[i].x, set[i].y, set[i].z } );
		EXPECT_NEAR( cube[i].x, set[i].x, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( cube[i].y, set[i].y, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( cube[i].z, set[i].z, most / 255.0f + 1.0e-6f );
	}
	// RGBE itself, on every platform
	for ( const auto& c : set ) {
		const pod::Vector3f back = limen::quant::decodeRGBE( limen::quant::encodeRGBE( c ) );
		const float most = std::max( { c.x, c.y, c.z } );
		EXPECT_NEAR( back.x, c.x, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( back.y, c.y, most / 255.0f + 1.0e-6f ); EXPECT_NEAR( back.z, c.z, most / 255.0f + 1.0e-6f );
	}
	EXPECT_EQ( limen::quant::encodeRGBE( { 0, 0, 0 } ), 0u );
})

// a graph's probes are beside it; a pack's or folder's graph.* uses its source's, beside the export, not in it
TEST(Ambient_ProbesOfAnExportAreItsSources, {
	for ( const auto& [ name, probes ] : { std::pair<const char*, const char*>{ "scene://zz/room.geom", "scene://zz/room.probes" }, { "scene://zz/room" LIMEN_PACK_SUFFIX "/graph.json", "scene://zz/room.probes" },
		{ "scene://zz/room/graph.json", "scene://zz/room.probes" }, { "scene://zz/world.shapes", "scene://zz/world.probes" } } ) {
		EXPECT_EQ( limen::graph::probesOf( name ), limen::stl::string( probes ) );
	}
})
