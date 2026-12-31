// a steady body (pod::PhysicsBody::steady: Source's NPCs' shadow bodies) is never pushed by what moves and meets it, `test Steady`
#include <limen/utils/math/physics/impl.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct Run { pod::Vector3f mover = {}, still = {}; };
	// two 80 kg spheres on no gravity, a metre apart along x; the first sent at the second at 3 m/s for a second, the second left be
	Run collide( bool moverSteady, bool stillSteady ) {
		auto saved = limen::physics::settings;
		Run run;
		{
			limen::physics::World world;
			world.gravity = { 0, 0, 0 };
			limen::Object moverObject, stillObject;
			auto& mover = limen::physics::create( world, moverObject, 80.0f, pod::Vector3f{} );
			limen::physics::initialize( mover, pod::Sphere{ 0.3f } );
			mover.transform->position = { 0, 0, 0 };
			mover.steady = moverSteady;
			auto& still = limen::physics::create( world, stillObject, 80.0f, pod::Vector3f{} );
			limen::physics::initialize( still, pod::Sphere{ 0.3f } );
			still.transform->position = { 1, 0, 0 };
			still.steady = stillSteady;
			const float step = limen::physics::settings.timestep;
			for ( float t = 0; t < 1.0f; t += step ) {
				mover.velocity = { 3, 0, 0 }; // (its own motor: kept going at it)
				limen::physics::substep( world, step, limen::physics::settings.substeps );
			}
			run.mover = mover.transform->position;
			run.still = still.transform->position;
			limen::physics::destroy( moverObject );
			limen::physics::destroy( stillObject );
		}
		limen::physics::settings = saved;
		return run;
	}
}

// what moves into a steady one stops against it, as against a wall
TEST(Steady_WhatMovesIntoASteadyBodyNeverPushesIt, {
	const auto run = collide( false, true );
	EXPECT_NEAR( run.still.x, 1.0f, 0.01f );
	EXPECT_TRUE( run.mover.x < 0.45f ); // (stopped about where they touch, 0.4)
})

// a steady one going into what moves pushes it, as a moving wall would
TEST(Steady_ASteadyBodyPushesWhatMoves, {
	const auto run = collide( true, false );
	EXPECT_TRUE( run.mover.x > 2.5f ); // (kept going)
	EXPECT_TRUE( run.still.x > run.mover.x + 0.55f );
})

// two steady ones, or two of neither, push each other as any two bodies do
TEST(Steady_TwoSteadyBodiesPushEachOtherAsAnyTwo, {
	const auto steady = collide( true, true ), neither = collide( false, false );
	EXPECT_TRUE( steady.still.x > 1.5f );
	EXPECT_NEAR( steady.still.x, neither.still.x, 0.05f );
	EXPECT_NEAR( steady.mover.x, neither.mover.x, 0.05f );
})
