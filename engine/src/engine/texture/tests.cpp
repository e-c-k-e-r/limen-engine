// a texture frame's runs (`test TextureFrame`): from one frame to another over a while, once or round, in whole frames by a rate
#include "frame.h"
#include <limen/engine/graph/animated.h>
#include <limen/utils/tests/tests.h>

TEST(TextureFrame_ARunGoesFromOneFrameToAnotherOnceOrRound, {
	limen::TextureFrameBehavior::State m;
	m.run.frame = 3.0f;
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 50.0 ), 3.0f, 1.0e-6f ); // (not running: its frame)
	// StartFloatLerp "0 59 1 0": 0 to 59 over a second, then held at 59
	m.run = { .frame = 0.0f, .from = 0.0f, .to = 59.0f, .start = 10.0, .seconds = 1.0f, .running = true, .loop = false, .stepped = false };
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 10.5 ), 29.5f, 1.0e-4f );
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 12.0 ), 59.0f, 1.0e-4f );
	// "0 9 .1 1": round every tenth of a second
	m.run = { .frame = 0.0f, .from = 0.0f, .to = 9.0f, .start = 10.0, .seconds = 0.1f, .running = true, .loop = true, .stepped = false };
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 10.15 ), 4.5f, 1.0e-3f );
	// StartAnimSequence "2 5 4 0": frames 2, 3, 4, 5 a quarter second each
	m.run = { .frame = 0.0f, .from = 2.0f, .to = 5.0f, .start = 0.0, .seconds = 1.0f, .running = true, .loop = false, .stepped = true };
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 0.1 ), 2.0f, 1.0e-6f );
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 0.6 ), 4.0f, 1.0e-6f );
	EXPECT_NEAR( limen::TextureFrameBehavior::frameAt( m, 5.0 ), 5.0f, 1.0e-6f );
})

// a texture held at a frame shows it whatever the time, its last past its end; let go, it plays again
TEST(TextureFrame_AHeldTextureShowsItsFrame, {
	limen::graph::TextureAnimations animations;
	limen::graph::TextureAnimations from;
	limen::graph::TextureAnimation clock;
	clock.texture = "clock"; clock.frames = { "clock", "clock@frame1", "clock@frame2" }; clock.seconds = 0.0f; clock.frame = 1;
	from.list.emplace_back( clock );
	limen::graph::addAnimations( animations, from );
	EXPECT_EQ( animations.played["clock"].held, 1 ); // (its own still frame)
	EXPECT_EQ( limen::graph::framesOf( animations, "clock" ), (size_t) 3 );
	limen::graph::holdFrame( animations, "clock", 7 );
	EXPECT_EQ( animations.played["clock"].held, 7 );
	EXPECT_EQ( limen::graph::framesOf( animations, "nothing" ), (size_t) 0 );
})
