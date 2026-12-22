// A point of a body held at a point of the world, softly (run with `test Pin`)
#include <limen/utils/math/physics/impl.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/physics/constraints.h>
#include <limen/utils/tests/tests.h>

#include <deque>

namespace {
	struct Bodies {
		limen::physics::World world;
		std::deque<limen::Object> objects;
		limen::stl::vector<pod::PhysicsBody*> bodies;
		Bodies() { world.gravity = { 0, -9.81f, 0 }; }
		~Bodies() { for ( auto& o : objects ) limen::physics::destroy( o ); }
		pod::PhysicsBody& box( float mass, const pod::Vector3f& at ) {
			auto& object = objects.emplace_back();
			auto& body = limen::physics::create( world, object, mass, pod::Vector3f{} );
			limen::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 0.1f, 0.1f, 0.1f } } );
			body.transform->position = at;
			body.linearDamping = 0.0f;
			body.angularDamping = 0.0f;
			bodies.push_back( &body );
			return body;
		}
	};
	void run( limen::physics::World& world, int frames ) { for ( int i = 0; i < frames; ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps ); }
}

TEST(Pin_ABodyIsHeldAtItsTargetAndNoFurtherThanItsSpringLetsItSag, {
	auto saved = limen::physics::settings;
	Bodies b;
	auto& body = b.box( 2.0f, { 0, 1, 0 } );
	auto& pin = limen::physics::pin( body, body.transform->position, 8.0f, 1.0f ); // the body's centre
	limen::physics::pinTarget( pin, { 1.0f, 2.0f, 0.0f } );
	run( b.world, 180 );
	EXPECT_NEAR( body.transform->position.x, 1.0f, 0.02f );
	EXPECT_NEAR( body.transform->position.y, 2.0f - 9.81f / std::pow( 2.0f * (float) M_PI * 8.0f, 2.0f ), 0.02f );
	EXPECT_TRUE( limen::physics::findPin( body ) == &pin );
	limen::physics::settings = saved;
})

TEST(Pin_ATargetThatMovesIsFollowedAndWakesTheBody, {
	auto saved = limen::physics::settings;
	Bodies b;
	auto& body = b.box( 1.0f, { 0, 1, 0 } );
	auto& pin = limen::physics::pin( body, body.transform->position, 10.0f, 1.0f );
	run( b.world, 300 ); // it has settled, and may sleep
	float worst = 0.0f;
	for ( int i = 0; i < 120; ++i ) {
		limen::physics::pinTarget( pin, { i * 0.02f, 1.0f, 0.0f } ); // a metre a second and a fifth
		limen::physics::substep( b.world, 1.0f / 60.0f, limen::physics::settings.substeps );
		worst = std::max( worst, std::fabs( body.transform->position.x - i * 0.02f ) );
	}
	EXPECT_LT( worst, 0.15f ); // it follows, a little behind
	EXPECT_GT( body.transform->position.x, 2.0f ); // and it got there: it did not sleep
	limen::physics::settings = saved;
})

TEST(Pin_ACantPullWithMoreThanItsMaxForce, {
	auto saved = limen::physics::settings;
	Bodies b;
	auto& body = b.box( 5.0f, { 0, 1, 0 } ); // 49 N of weight
	auto& pin = limen::physics::pin( body, body.transform->position, 8.0f, 1.0f, 0.0f, 5.0f ); // and 5 N to hold it with
	(void) pin;
	run( b.world, 60 );
	EXPECT_LT( body.transform->position.y, 0.0f ); // it falls
	limen::physics::settings = saved;
})

TEST(Pin_AnEndOfAChainIsHeldAndTheRestIsDraggedByItsJoints, {
	auto saved = limen::physics::settings;
	Bodies b;
	for ( int i = 0; i < 6; ++i ) { auto& box = b.box( 1.0f, { 0, 3.0f - i * 0.3f, 0 } ); box.linearDamping = 0.6f; box.angularDamping = 0.6f; }
	for ( int i = 1; i < 6; ++i ) {
		auto& joint = limen::physics::constrain( *b.bodies[i - 1], *b.bodies[i] );
		limen::physics::constrainBallSocket( joint, pod::Vector3f{ 0, 3.0f - ( i - 0.5f ) * 0.3f, 0 } );
	}
	auto& pin = limen::physics::pin( *b.bodies[0], b.bodies[0]->transform->position, 8.0f, 1.0f, 6.0f ); // the first is held, for the six of them
	limen::physics::pinTarget( pin, { 1.0f, 3.0f, 0.0f } );
	run( b.world, 360 );
	EXPECT_NEAR( b.bodies[0]->transform->position.x, 1.0f, 0.05f );
	EXPECT_GT( b.bodies[5]->transform->position.y, 1.0f );
	for ( int i = 1; i < 6; ++i ) EXPECT_NEAR( limen::vector::distance( b.bodies[i - 1]->transform->position, b.bodies[i]->transform->position ), 0.3f, 0.03f );
	limen::physics::settings = saved;
})

TEST(Pin_LettingGoReleasesTheBody, {
	auto saved = limen::physics::settings;
	Bodies b;
	auto& body = b.box( 1.0f, { 0, 1, 0 } );
	limen::physics::pin( body, body.transform->position, 8.0f, 1.0f );
	EXPECT_EQ( body.activity.constraints, (uint32_t) 2 );
	limen::physics::unpin( body );
	EXPECT_TRUE( limen::physics::findPin( body ) == NULL );
	EXPECT_EQ( body.activity.constraints, (uint32_t) 0 );
	run( b.world, 60 );
	EXPECT_LT( body.transform->position.y, 0.0f ); // it is a body that falls again
	limen::physics::settings = saved;
})
