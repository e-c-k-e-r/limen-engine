// bodies in a medium (`test Media`)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct Pond { float y = 0, submerged = 0, speed = 0; };
	// a 1 m box of this mass let go above a pond (surface at 0, 5 m deep, floor under it), where it is after `seconds`
	Pond drop( float mass, float seconds, bool character = false ) {
		auto saved = limen::physics::settings;
		Pond result;
		{
			limen::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			limen::Object floorObject, boxObject;
			auto& floor = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			floor.transform->position = { 0, -5.5f, 0 };
			limen::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
			pod::Medium water;
			water.kind = pod::Medium::WATER; water.min = { -10, -5, -10 }; water.max = { 10, 3, 10 }; water.surface = 0.0f;
			limen::physics::addMedium( world, water );
			auto& box = limen::physics::create( world, boxObject, mass, pod::Vector3f{} );
			limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } } );
			if ( character ) box.collider.category = pod::Collider::CATEGORY_PLAYER;
			box.transform->position = { 0, 2.0f, 0 };
			box.linearDamping = 0.0f;
			for ( int i = 0; i < int( seconds * 60.0f ); ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
			result.y = box.transform->position.y;
			result.submerged = box.water.submerged;
			result.speed = limen::vector::magnitude( box.velocity );
			limen::physics::destroy( boxObject );
			limen::physics::destroy( floorObject );
		}
		limen::physics::settings = saved;
		return result;
	}
}

// half the water's density floats half under, a 1 m box of 500 kg
TEST(Media_ABodyLighterThanWaterFloats, {
	auto r = drop( 500.0f, 12.0f );
	EXPECT_NEAR( r.y, 0.0f, 0.12f ); // its centre at the surface: half under
	EXPECT_NEAR( r.submerged, 0.5f, 0.12f );
	EXPECT_TRUE( r.speed < 0.2f );
})
TEST(Media_ABodyHeavierThanWaterSinks, {
	auto r = drop( 2500.0f, 12.0f );
	EXPECT_NEAR( r.y, -4.5f, 0.15f ); // on the floor, 5 m down
	EXPECT_NEAR( r.submerged, 1.0f, 0.05f );
})
TEST(Media_ACharacterFloatsWithItsHeadOut, {
	auto heavy = drop( 2500.0f, 14.0f, true ), light = drop( 100.0f, 14.0f, true );
	EXPECT_NEAR( heavy.submerged, 0.85f, 0.1f );
	EXPECT_NEAR( light.submerged, 0.85f, 0.1f );
	EXPECT_TRUE( heavy.speed < 0.3f && light.speed < 0.3f );
})
// the volume of what the body is
TEST(Media_TheVolumeIsWhatTheColliderFills, {
	pod::PhysicsBody box;
	box.collider.type = pod::ShapeType::OBB; box.collider.obb.extent = { 0.5f, 1.0f, 0.25f };
	EXPECT_NEAR( limen::physics::volume( box ), 1.0f, 1.0e-5f ); // 1 x 2 x 0.5
	pod::PhysicsBody ball;
	ball.collider.type = pod::ShapeType::SPHERE; ball.collider.sphere.radius = 0.5f;
	EXPECT_NEAR( limen::physics::volume( ball ), 4.0f / 3.0f * float( M_PI ) * 0.125f, 1.0e-5f );
})
// at a ladder by how much of the body is in its box, side by centre
TEST(Media_ALadderIsAtByTheShareOfTheBodyThatIsInIt, {
	limen::physics::World world;
	pod::Medium ladder;
	ladder.kind = pod::Medium::CLIMB; ladder.min = { -0.2f, 0.0f, -1.0f }; ladder.max = { 0.2f, 3.0f, 1.0f }; ladder.normal = { -1, 0, 0 };
	limen::physics::addMedium( world, ladder );
	auto at = [&]( float y ) {
		limen::Object object;
		auto& body = limen::physics::create( world, object, 80.0f, pod::Vector3f{} );
		body.transform->position = { 0.0f, y, 0.0f };
		limen::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 0.3f, 0.9f, 0.3f } } );
		impl::applyMedia( body, 1.0f / 60.0f );
		pod::MediumState state = body.ladder;
		limen::physics::destroy( object );
		return state;
	};
	auto foot = at( 0.9f ), mid = at( 2.0f ), top = at( 3.9f ), over = at( 5.0f );
	EXPECT_TRUE( foot.kind == pod::Medium::CLIMB && foot.submerged > 0.95f );
	EXPECT_TRUE( mid.kind == pod::Medium::CLIMB && mid.submerged > 0.95f );
	EXPECT_TRUE( top.kind == pod::Medium::CLIMB && top.submerged < 0.1f ); // feet 3.0: on it, not in it
	EXPECT_TRUE( over.kind == pod::Medium::NONE );
	EXPECT_NEAR( foot.centre.y, 1.5f, 1.0e-5f );
})
TEST(Media_ALadderIsFoundWithinReach, {
	limen::physics::World world;
	pod::Medium ladder;
	ladder.kind = pod::Medium::CLIMB; ladder.min = { -0.2f, 0.0f, -1.0f }; ladder.max = { 0.2f, 3.0f, 1.0f }; ladder.normal = { -1, 0, 0 };
	limen::physics::addMedium( world, ladder );
	auto inReach = [&]( float x, float y, float reach ) {
		limen::Object object;
		auto& body = limen::physics::create( world, object, 80.0f, pod::Vector3f{} );
		body.transform->position = { x, y, 0.0f };
		limen::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 0.3f, 0.9f, 0.3f } } );
		pod::Medium found;
		const bool result = limen::physics::findLadder( body, reach, found );
		limen::physics::destroy( object );
		return result;
	};
	EXPECT_TRUE( inReach( -1.0f, 0.9f, 1.5f ) ); // 0.5 m from it, at its foot
	EXPECT_TRUE( !inReach( -3.0f, 0.9f, 1.5f ) ); // too far
	EXPECT_TRUE( inReach( -1.0f, 4.4f, 1.5f ) ); // feet at 3.5, on the floor over its top
	EXPECT_TRUE( !inReach( -1.0f, 6.5f, 1.5f ) ); // a storey over it
})
TEST(Media_WaterIsFoundAtAPointUnderItsSurface, {
	limen::physics::World world;
	pod::Medium water;
	water.kind = pod::Medium::WATER; water.min = { -5.0f, -4.0f, -5.0f }; water.max = { 5.0f, 1.0f, 5.0f }; water.surface = 0.0f; water.fog = { 0.1f, 0.2f, 0.3f }; water.fogEnd = 7.0f;
	limen::physics::addMedium( world, water );
	pod::Medium found;
	EXPECT_TRUE( limen::physics::waterAt( world, { 0.0f, -1.0f, 0.0f }, found ) );
	EXPECT_NEAR( found.fogEnd, 7.0f, 1.0e-6f );
	EXPECT_NEAR( found.fog.z, 0.3f, 1.0e-6f );
	EXPECT_TRUE( !limen::physics::waterAt( world, { 0.0f, 0.5f, 0.0f }, found ) ); // over the surface, in the box
	EXPECT_TRUE( limen::physics::waterAt( world, { 0.0f, 0.2f, 0.0f }, found, 0.3f ) );
	EXPECT_TRUE( !limen::physics::waterAt( world, { 0.0f, 0.4f, 0.0f }, found, 0.3f ) );
	EXPECT_TRUE( !limen::physics::waterAt( world, { 9.0f, -1.0f, 0.0f }, found ) ); // beside it
	EXPECT_TRUE( !limen::physics::waterAt( world, { 0.0f, -6.0f, 0.0f }, found ) ); // under it
})
