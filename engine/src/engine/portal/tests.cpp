// portals (`test Portal`): what stops a portal's shot
#include <limen/engine/portal/behavior.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/tests/tests.h>

// an enabled cleanser's bounds stop a shot that crosses them, where it goes in (from inside: where it starts); a disabled one, or one off the way, none
TEST(Portal_AnEmancipationGrillStopsAShotThatCrossesIt, {
	limen::Object root;
	root.setUid();
	auto& grill = root.createChild().as<limen::Object>();
	grill.setUid();
	grill.getComponent<pod::PhysicsBody>().bounds = { { -1.0f, 0.0f, 4.9f }, { 1.0f, 2.0f, 5.1f } }; // a thin wall of it 5 m ahead
	limen::CleanserBehavior::initialize( grill );
	auto& m = grill.getComponent<limen::CleanserBehavior::State>();
	m.enabled = true;
	pod::Vector3f at = {};
	EXPECT_TRUE( limen::portal::cleansed( { 0, 1, 0 }, { 0, 1, 10 }, &at ) );
	EXPECT_NEAR( at.z, 4.9f, 1.0e-4f ); EXPECT_NEAR( at.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( limen::portal::cleansed( { 0, 1, 5 }, { 0, 1, 10 }, &at ) ); // (standing in it)
	EXPECT_NEAR( at.z, 5.0f, 1.0e-4f );
	EXPECT_FALSE( limen::portal::cleansed( { 0, 1, 0 }, { 0, 1, 4 } ) ); // (the wall before it)
	EXPECT_FALSE( limen::portal::cleansed( { 3, 1, 0 }, { 3, 1, 10 } ) ); // (beside it)
	m.enabled = false;
	EXPECT_FALSE( limen::portal::cleansed( { 0, 1, 0 }, { 0, 1, 10 } ) );
	limen::CleanserBehavior::destroy( grill );
	root.removeChild( grill );
})
