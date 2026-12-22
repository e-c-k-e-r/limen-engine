// a collider not centred on its origin (Source prop, origin at base) behaves like a centred one, `test Offset`
#include <uf/utils/math/physics/impl.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

namespace {
	struct Rest { pod::Vector3f center; pod::Quaternion<> orientation; float tilt = 0; };
	Rest tip( float lift, float angle, float seconds ) {
		auto saved = uf::physics::settings;
		Rest result;
		{
			uf::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			uf::Object floorObject, boxObject;
			auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
			floor.transform->position = { 0, -0.5f, 0 };
			auto& box = uf::physics::create( world, boxObject, 2.0f, pod::Vector3f{} );
			uf::physics::initialize( box, pod::OBB{ .center = { 0, lift, 0 }, .extent = { 0.25f, 0.5f, 0.25f } } );
			auto q = uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, angle );
			const pod::Vector3f centerWorld = { 0, 0.62f, 0 };
			box.transform->orientation = q;
			box.transform->position = centerWorld - uf::quaternion::rotate( q, pod::Vector3f{ 0, lift, 0 } );
			for ( int i = 0; i < int( seconds * 60.0f ); ++i ) uf::physics::substep( world, 1.0f / 60.0f, uf::physics::settings.substeps );
			result.orientation = box.transform->orientation;
			result.center = box.transform->position + uf::quaternion::rotate( box.transform->orientation, pod::Vector3f{ 0, lift, 0 } );
			auto up = uf::quaternion::rotate( box.transform->orientation, pod::Vector3f{ 0, 1, 0 } );
			result.tilt = std::acos( std::clamp( up.y, -1.0f, 1.0f ) );
			uf::physics::destroy( boxObject );
			uf::physics::destroy( floorObject );
		}
		uf::physics::settings = saved;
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
