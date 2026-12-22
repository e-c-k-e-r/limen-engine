// a collider not centred on its origin (Source prop, origin at base) behaves like a centred one, `test Offset`
#include <limen/utils/math/physics/impl.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	struct Rest { pod::Vector3f center; pod::Quaternion<> orientation; float tilt = 0; };
	Rest tip( float lift, float angle, float seconds ) {
		auto saved = limen::physics::settings;
		Rest result;
		{
			limen::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			limen::Object floorObject, boxObject;
			auto& floor = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			limen::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
			floor.transform->position = { 0, -0.5f, 0 };
			auto& box = limen::physics::create( world, boxObject, 2.0f, pod::Vector3f{} );
			limen::physics::initialize( box, pod::OBB{ .center = { 0, lift, 0 }, .extent = { 0.25f, 0.5f, 0.25f } } );
			auto q = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, angle );
			const pod::Vector3f centerWorld = { 0, 0.62f, 0 };
			box.transform->orientation = q;
			box.transform->position = centerWorld - limen::quaternion::rotate( q, pod::Vector3f{ 0, lift, 0 } );
			for ( int i = 0; i < int( seconds * 60.0f ); ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
			result.orientation = box.transform->orientation;
			result.center = box.transform->position + limen::quaternion::rotate( box.transform->orientation, pod::Vector3f{ 0, lift, 0 } );
			auto up = limen::quaternion::rotate( box.transform->orientation, pod::Vector3f{ 0, 1, 0 } );
			result.tilt = std::acos( std::clamp( up.y, -1.0f, 1.0f ) );
			limen::physics::destroy( boxObject );
			limen::physics::destroy( floorObject );
		}
		limen::physics::settings = saved;
		return result;
	}
}

// the same box, the same push, the same fall: where the origin is does not change what the body is
TEST(Offset_ATippedBoxFallsTheSameWhereverItsOriginIs, {
	for ( float angle : { 0.15f, 0.6f } ) {
		auto centered = tip( 0.0f, angle, 3.0f ), lifted = tip( 0.5f, angle, 3.0f );
		EXPECT_NEAR( lifted.tilt, centered.tilt, 0.1f );
		EXPECT_NEAR( lifted.center.y, centered.center.y, 0.05f );
	}
})
