// a rope's shape (`test Rope`): taut between its ends, sagging with slack, hanging straight down, its curve through its nodes
#include <limen/engine/effect/rope.h>
#include <limen/utils/tests/tests.h>

TEST(Rope_ARopeHangsAsItsSlackSays, {
	const pod::Vector3f from = { 0, 0, 0 }, to = { 4, 0, 0 }, gravity = { 0, -38.1f, 0 };
	// no slack: straight between its ends
	limen::rope::Simulation taut;
	limen::rope::start( taut, from, to, 10, -1.9f );
	for ( int i = 0; i < 250; ++i ) limen::rope::step( taut, from, to, gravity, limen::rope::STEP );
	for ( const auto& x : taut.x ) EXPECT_NEAR( x.y, 0.0f, 0.05f ); // (its springs give a little under Source's strong pull)
	// a metre of slack: it sags in the middle, its springs as long as they are
	limen::rope::Simulation slack;
	limen::rope::start( slack, from, to, 10, 1.0f );
	EXPECT_NEAR( slack.rest, 5.0f / 9.0f, 1.0e-5f );
	for ( int i = 0; i < 500; ++i ) limen::rope::step( slack, from, to, gravity, limen::rope::STEP );
	EXPECT_NEAR( slack.x[4].y, -1.3f, 0.15f ); // (a parabola's sqrt( 3 * 4 * 1 / 8 ) at its middle, and its springs' give)
	EXPECT_NEAR( slack.x.front().y, 0.0f, 1.0e-6f ); EXPECT_NEAR( slack.x.back().x, 4.0f, 1.0e-6f );
	// at rest it is still
	EXPECT_FALSE( limen::rope::step( slack, from, to, gravity, limen::rope::STEP * 2.0f ) );
	// its far end loose: it hangs straight down from its first
	slack.endHeld = false;
	for ( int i = 0; i < 2000; ++i ) limen::rope::step( slack, from, to, gravity, limen::rope::STEP );
	EXPECT_NEAR( slack.x.back().x, 0.0f, 0.1f );
	EXPECT_NEAR( slack.x.back().y, -5.0f, 0.2f );
	// drawn: its nodes and two between each two, through them
	const auto curve = limen::rope::curve( slack, 2 );
	EXPECT_EQ( curve.size(), (size_t) ( 10 + 9 * 2 ) );
	EXPECT_NEAR( limen::vector::distance( curve[3], slack.x[1] ), 0.0f, 1.0e-6f );
})
