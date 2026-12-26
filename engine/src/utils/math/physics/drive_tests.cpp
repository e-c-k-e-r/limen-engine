// a body driven to a pose (limen::physics::driveTo: what the physics and gravity guns hold) closes on it by the step, not the frame, `test Drive`
#include <limen/utils/math/physics/impl.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct Run { float farthest = 0, last = 0, turned = 0; pod::Vector3f centre = {}; };
	// a box whose origin is off its centre, driven 1 m along x and a quarter turn about y; `frames` a second each giving the pose again, the
	// physics stepping at its fixed rate in between as the engine's does; how far along the way it went at most, and where it ends
	Run drive( float frames, float arrive, float speed, float seconds, bool floor = false, float targetY = 0.5f ) {
		auto saved = limen::physics::settings;
		Run run;
		{
			limen::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			limen::Object groundObject, boxObject;
			if ( floor ) {
				auto& ground = limen::physics::create( world, groundObject, 0.0f, pod::Vector3f{} );
				limen::physics::initialize( ground, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
				ground.transform->position = { 0, -0.5f, 0 };
			}
			auto& box = limen::physics::create( world, boxObject, 5.0f, pod::Vector3f{} );
			limen::physics::initialize( box, pod::OBB{ .center = { 0, 0.3f, 0 }, .extent = { 0.25f, 0.25f, 0.25f } } );
			box.transform->position = { 0, 0.5f, 0 };
			const pod::Vector3f to = { 1, targetY, 0 };
			const auto turn = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.5707963f );
			const float step = limen::physics::settings.timestep;
			float accumulated = 0;
			for ( int frame = 0; frame < int( seconds * frames ); ++frame ) {
				limen::physics::driveTo( box, to, turn, arrive, speed );
				for ( accumulated += 1.0f / frames; accumulated >= step; accumulated -= step ) limen::physics::substep( world, step, limen::physics::settings.substeps );
				run.farthest = std::max( run.farthest, box.transform->position.x );
			}
			run.last = box.transform->position.x;
			run.turned = 2.0f * std::acos( std::clamp( std::abs( limen::quaternion::multiply( turn, limen::quaternion::inverse( box.transform->orientation ) ).w ), 0.0f, 1.0f ) );
			run.centre = box.transform->position + limen::quaternion::rotate( box.transform->orientation, pod::Vector3f{ 0, 0.3f, 0 } );
			limen::physics::destroy( boxObject );
			if ( floor ) limen::physics::destroy( groundObject );
		}
		limen::physics::settings = saved;
		return run;
	}
}

// the guns' gains were the frame's: past twice the physics' rate what they held swung past where it was held, further each step
TEST(Drive_ADrivenBodyClosesOnItsPoseWithoutPassingItAtAnyFrameRate, {
	for ( float frames : { 30.0f, 60.0f, 144.0f, 300.0f } ) {
		for ( float arrive : { 0.0f, 0.05f } ) {
			auto run = drive( frames, arrive, 0.0f, 1.0f );
			EXPECT_TRUE( run.farthest <= 1.0f + 1e-3f );
			EXPECT_NEAR( run.last, 1.0f, 1e-3f );
			EXPECT_TRUE( run.turned < 0.01f ); // (and turned to its pose, about its centre)
		}
	}
})

// no faster than it is let go
TEST(Drive_ADrivenBodyGoesNoFasterThanItsSpeed, {
	auto run = drive( 60.0f, 0.0f, 1.0f, 0.5f );
	EXPECT_TRUE( run.last <= 0.5f + 0.02f );
	EXPECT_TRUE( run.last >= 0.5f - 0.05f );
})

// what it meets stops it: driven into the floor (at the gravity gun's 25.4 m/s: nothing stops what goes through it in a step) it stays on it
TEST(Drive_ADrivenBodyStopsAgainstWhatItMeets, {
	auto run = drive( 60.0f, 0.0f, 25.4f, 1.0f, true, -1.0f );
	EXPECT_TRUE( run.centre.y > 0.2f );
})
