// reflection probes: the nearest a drawn object takes, given back with their graph (`test Reflection`)
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>

TEST(Reflection_TheNearestProbeIsTaken, {
	pod::ReflectionProbes probes;
	EXPECT_EQ( limen::graph::reflection::nearest( probes, { 0, 0, 0 } ), -1 );
	limen::graph::reflection::add( probes, { 0, 0, 0 }, 4, 1 );
	limen::graph::reflection::add( probes, { 10, 0, 0 }, 9, 2 );
	limen::graph::reflection::add( probes, { 5, 0, 0 }, -1, 2 ); // no cube map: no probe
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_EQ( limen::graph::reflection::nearest( probes, { 2, 1, 0 } ), 4 );
	EXPECT_EQ( limen::graph::reflection::nearest( probes, { 7, 0, -1 } ), 9 );
})

TEST(Reflection_AGraphsProbesGoWithItAndWhoTookOneTakesAgain, {
	pod::ReflectionProbes probes;
	limen::graph::reflection::add( probes, { 0, 0, 0 }, 4, 1 );
	limen::graph::reflection::add( probes, { 10, 0, 0 }, 9, 2 );
	const uint32_t revision = probes.revision;
	EXPECT_EQ( limen::graph::reflection::remove( probes, 0 ), size_t(0) ); // no owner's
	EXPECT_EQ( limen::graph::reflection::remove( probes, 2 ), size_t(1) );
	EXPECT_TRUE( probes.revision != revision );
	EXPECT_EQ( limen::graph::reflection::nearest( probes, { 9, 0, 0 } ), 4 );
})

TEST(Reflection_AModelDescribesItsProbes, {
	ext::json::Value keys;
	for ( size_t i = 0; i < 3; ++i ) keys["reflection"]["probes"][0]["position"][i] = 1.0f + (float) i;
	keys["reflection"]["probes"][0]["texture"] = "maps/x/c1_2_3";
	const auto described = limen::description::fromKeys( keys );
	limen::graph::reflection::Probes read;
	limen::description::load( { described.get() }, limen::graph::reflection::Probes::properties(), &read );
	EXPECT_EQ( read.probes.size(), size_t(1) );
	if ( read.probes.empty() ) return;
	EXPECT_FLOAT_EQ( read.probes[0].position.y, 2.0f );
	EXPECT_TRUE( read.probes[0].texture == "maps/x/c1_2_3" );
})
