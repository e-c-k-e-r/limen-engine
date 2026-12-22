// A point of a body held at a point of the world, softly (run with `test Pin`)
#include <uf/utils/math/physics/impl.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/physics/constraints.h>
#include <uf/utils/tests/tests.h>

#include <deque>

namespace {
	struct Bodies {
		uf::physics::World world;
		std::deque<uf::Object> objects;
		uf::stl::vector<pod::PhysicsBody*> bodies;
		Bodies() { world.gravity = { 0, -9.81f, 0 }; }
		~Bodies() { for ( auto& o : objects ) uf::physics::destroy( o ); }
		pod::PhysicsBody& box( float mass, const pod::Vector3f& at ) {
			auto& object = objects.emplace_back();
			auto& body = uf::physics::create( world, object, mass, pod::Vector3f{} );
			uf::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 0.1f, 0.1f, 0.1f } } );
			body.transform->position = at;
			body.linearDamping = 0.0f;
			body.angularDamping = 0.0f;
			bodies.push_back( &body );
			return body;
		}
	};
	void run( uf::physics::World& world, int frames ) { for ( int i = 0; i < frames; ++i ) uf::physics::substep( world, 1.0f / 60.0f, uf::physics::settings.substeps ); }
}

TEST(Pin_ABodyIsHeldAtItsTargetAndNoFurtherThanItsSpringLetsItSag, {
	auto saved = uf::physics::settings;
	Bodies b;
	auto& body = b.box( 2.0f, { 0, 1, 0 } );
	auto& pin = uf::physics::pin( body, body.transform->position, 8.0f, 1.0f ); // the body's centre
	uf::physics::pinTarget( pin, { 1.0f, 2.0f, 0.0f } );
	run( b.world, 180 );
	EXPECT_NEAR( body.transform->position.x, 1.0f, 0.02f );
	EXPECT_NEAR( body.transform->position.y, 2.0f - 9.81f / std::pow( 2.0f * (float) M_PI * 8.0f, 2.0f ), 0.02f );
	EXPECT_TRUE( uf::physics::findPin( body ) == &pin );
	uf::physics::settings = saved;
})

TEST(Pin_ATargetThatMovesIsFollowedAndWakesTheBody, {
	auto saved = uf::physics::settings;
	Bodies b;
	auto& body = b.box( 1.0f, { 0, 1, 0 } );
	auto& pin = uf::physics::pin( body, body.transform->position, 10.0f, 1.0f );
	run( b.world, 300 ); // it has settled, and may sleep
	float worst = 0.0f;
	for ( int i = 0; i < 120; ++i ) {
		uf::physics::pinTarget( pin, { i * 0.02f, 1.0f, 0.0f } ); // a metre a second and a fifth
		uf::physics::substep( b.world, 1.0f / 60.0f, uf::physics::settings.substeps );
		worst = std::max( worst, std::fabs( body.transform->position.x - i * 0.02f ) );
	}
	EXPECT_LT( worst, 0.15f ); // it follows, a little behind
	EXPECT_GT( body.transform->position.x, 2.0f ); // and it got there: it did not sleep
	uf::physics::settings = saved;
})

TEST(Pin_ACantPullWithMoreThanItsMaxForce, {
	auto saved = uf::physics::settings;
	Bodies b;
	auto& body = b.box( 5.0f, { 0, 1, 0 } ); // 49 N of weight
	auto& pin = uf::physics::pin( body, body.transform->position, 8.0f, 1.0f, 0.0f, 5.0f ); // and 5 N to hold it with
	(void) pin;
	run( b.world, 60 );
	EXPECT_LT( body.transform->position.y, 0.0f ); // it falls
	uf::physics::settings = saved;
})

TEST(Pin_AnEndOfAChainIsHeldAndTheRestIsDraggedByItsJoints, {
	auto saved = uf::physics::settings;
	Bodies b;
	for ( int i = 0; i < 6; ++i ) { auto& box = b.box( 1.0f, { 0, 3.0f - i * 0.3f, 0 } ); box.linearDamping = 0.6f; box.angularDamping = 0.6f; }
	for ( int i = 1; i < 6; ++i ) {
		auto& joint = uf::physics::constrain( *b.bodies[i - 1], *b.bodies[i] );
		uf::physics::constrainBallSocket( joint, pod::Vector3f{ 0, 3.0f - ( i - 0.5f ) * 0.3f, 0 } );
	}
	auto& pin = uf::physics::pin( *b.bodies[0], b.bodies[0]->transform->position, 8.0f, 1.0f, 6.0f ); // the first is held, for the six of them
	uf::physics::pinTarget( pin, { 1.0f, 3.0f, 0.0f } );
	run( b.world, 360 );
	EXPECT_NEAR( b.bodies[0]->transform->position.x, 1.0f, 0.05f );
	EXPECT_GT( b.bodies[5]->transform->position.y, 1.0f );
	for ( int i = 1; i < 6; ++i ) EXPECT_NEAR( uf::vector::distance( b.bodies[i - 1]->transform->position, b.bodies[i]->transform->position ), 0.3f, 0.03f );
	uf::physics::settings = saved;
})

TEST(Pin_LettingGoReleasesTheBody, {
	auto saved = uf::physics::settings;
	Bodies b;
	auto& body = b.box( 1.0f, { 0, 1, 0 } );
	uf::physics::pin( body, body.transform->position, 8.0f, 1.0f );
	EXPECT_EQ( body.activity.constraints, (uint32_t) 2 );
	uf::physics::unpin( body );
	EXPECT_TRUE( uf::physics::findPin( body ) == NULL );
	EXPECT_EQ( body.activity.constraints, (uint32_t) 0 );
	run( b.world, 60 );
	EXPECT_LT( body.transform->position.y, 0.0f ); // it is a body that falls again
	uf::physics::settings = saved;
})
