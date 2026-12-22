// What a body does when it meets something that does not move (run with `test Restitution`)
#include <uf/utils/math/physics/impl.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

namespace {
	struct Bounce { float peak = 0; float leaving = 0; };
	Bounce drop( float restitution, float height ) {
		auto saved = uf::physics::settings;
		Bounce result;
		{
			uf::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			uf::Object floorObject, ballObject;
			auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
			floor.transform->position = { 0, -0.5f, 0 };
			floor.material.restitution = 1.0f;
			auto& ball = uf::physics::create( world, ballObject, 1.0f, pod::Vector3f{} );
			uf::physics::initialize( ball, pod::Sphere{ 0.2f } );
			ball.transform->position = { 0, 0.2f + height, 0 };
			ball.material.restitution = restitution;
			ball.linearDamping = 0.0f;
			bool landed = false;
			for ( int i = 0; i < 240; ++i ) {
				uf::physics::substep( world, 1.0f / 60.0f, uf::physics::settings.substeps );
				if ( ball.velocity.y > 0.05f ) { landed = true; result.leaving = std::max( result.leaving, ball.velocity.y ); }
				if ( landed ) result.peak = std::max( result.peak, ball.transform->position.y - 0.2f );
			}
			uf::physics::destroy( ballObject );
			uf::physics::destroy( floorObject );
		}
		uf::physics::settings = saved;
		return result;
	}
}

TEST(Restitution_ABallBouncesOffAStaticFloor, {
	auto r = drop( 0.5f, 2.0f ); // arrives at 6.3 m/s
	EXPECT_NEAR( r.leaving, 0.5f * 6.26f, 0.4f );
	EXPECT_TRUE( r.peak > 0.35f && r.peak < 0.6f );
})
TEST(Restitution_ABallWithNoneDoesNotBounce, {
	auto r = drop( 0.0f, 2.0f );
	EXPECT_NEAR( r.peak, 0.0f, 0.02f );
})
// what closes slower than the threshold is a body settling, not an impact
TEST(Restitution_ASlowLandingDoesNotBounce, {
	auto r = drop( 0.9f, 0.04f ); // 0.9 m/s
	EXPECT_NEAR( r.peak, 0.0f, 0.02f );
})
