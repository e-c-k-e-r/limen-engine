// Chains of bodies joined by constraints, the way a ragdoll is (run with `test RagdollChain`)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/physics/constraints.h>
#include <limen/utils/tests/tests.h>

#include <deque>

namespace {
	struct Chain {
		limen::physics::World world;
		std::deque<limen::Object> objects;
		limen::stl::vector<pod::PhysicsBody*> bodies;
		limen::stl::vector<pod::Constraint*> joints;
		~Chain() { for ( auto& o : objects ) limen::physics::destroy( o ); }
	};
	void build( Chain& chain, int count, float length, float swing, float twist, float topMass = 1.0f ) {
		chain.world.gravity = { 0, -9.81f, 0 };
		for ( int i = 0; i < count; ++i ) {
			auto& object = chain.objects.emplace_back();
			float radius = 0.05f;
			float half = std::max( length * 0.5f - radius, 0.01f );
			auto& body = limen::physics::create( chain.world, object, 1.0f );
			limen::physics::initialize( body, pod::Capsule{ radius, { 0, half, 0 } } );
			body.transform->position = { 0, -( i + 0.5f ) * length, 0 };
			chain.bodies.push_back( &body );
		}
		for ( int i = 1; i < count; ++i ) {
			auto& joint = limen::physics::constrain( *chain.bodies[i - 1], *chain.bodies[i] );
			limen::physics::constrainConeTwist( joint, pod::Vector3f{ 0, -i * length, 0 }, pod::Vector3f{ 0, -1, 0 }, swing, twist );
			chain.joints.push_back( &joint );
		}
	}
	// how far apart the two ends of a joint are (they are one point when it holds)
	float jointGap( pod::Constraint& joint ) {
		auto tA = impl::getTransform( *joint.a );
		auto tB = impl::getTransform( *joint.b );
		return limen::vector::distance( impl::apply( tA, joint.coneTwist.localAnchorA ), impl::apply( tB, joint.coneTwist.localAnchorB ) );
	}
	pod::Vector3f centre( Chain& chain ) {
		pod::Vector3f c = {};
		for ( auto* b : chain.bodies ) c += impl::getTransform( *b ).position;
		return c / (float) chain.bodies.size();
	}
}

TEST(RagdollChain_FallsAtGravityAndHoldsTogether, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	Chain chain;
	build( chain, 6, 0.3f, (float) M_PI, (float) M_PI );
	float y0 = centre( chain ).y;
	float maxGap = 0;
	const float dt = 1.0f / 60.0f;
	for ( int i = 0; i < 60; ++i ) {
		limen::physics::substep( chain.world, dt, limen::physics::settings.substeps );
		for ( auto* j : chain.joints ) maxGap = std::max( maxGap, jointGap( *j ) );
	}
	float fell = y0 - centre( chain ).y;
	EXPECT_NEAR( fell, 4.905f, 0.1f ); // free fall
	EXPECT_TRUE( maxGap < 1.0e-3f ); // and the joints held
	limen::physics::settings = saved;
})

namespace {
	float restlessness( float swing, float twist, bool horizontal, float* gapOut = nullptr, bool* asleepOut = nullptr ) {
		Chain chain;
		chain.world.gravity = { 0, -9.81f, 0 };
		auto& floor = chain.objects.emplace_back();
		auto& ground = limen::physics::create( chain.world, floor, 0.0f );
		ground.transform->position = { 0, -0.5f, 0 };
		limen::physics::initialize( ground, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
		const float length = 0.25f, radius = 0.05f;
		for ( int i = 0; i < 6; ++i ) {
			auto& object = chain.objects.emplace_back();
			auto& body = limen::physics::create( chain.world, object, 3.0f );
			float half = length * 0.5f - radius;
			pod::Vector3f axis = horizontal ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 1, 0 };
			limen::physics::initialize( body, pod::Capsule{ radius, axis * half } );
			body.transform->position = horizontal ? pod::Vector3f{ ( i + 0.5f ) * length, 0.3f, 0 } : pod::Vector3f{ 0, 0.3f + ( i + 0.5f ) * length, 0 };
			chain.bodies.push_back( &body );
		}
		for ( int i = 1; i < 6; ++i ) {
			auto& joint = limen::physics::constrain( *chain.bodies[i - 1], *chain.bodies[i] );
			pod::Vector3f pivot = horizontal ? pod::Vector3f{ i * length, 0.3f, 0 } : pod::Vector3f{ 0, 0.3f + i * length, 0 };
			limen::physics::constrainConeTwist( joint, pivot, horizontal ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 1, 0 }, swing, twist );
			chain.joints.push_back( &joint );
		}
		const float dt = 1.0f / 60.0f;
		for ( int i = 0; i < 240; ++i ) limen::physics::substep( chain.world, dt, limen::physics::settings.substeps );
		float fastest = 0, gap = 0;
		for ( int i = 0; i < 60; ++i ) {
			limen::physics::substep( chain.world, dt, limen::physics::settings.substeps );
			for ( auto* b : chain.bodies ) fastest = std::max( fastest, limen::vector::norm( b->velocity ) );
			for ( auto* j : chain.joints ) gap = std::max( gap, jointGap( *j ) );
		}
		if ( gapOut ) *gapOut = gap;
		if ( asleepOut ) { *asleepOut = true; for ( auto* b : chain.bodies ) *asleepOut = *asleepOut && !b->activity.awake; }
		return fastest;
	}
}
TEST(RagdollChain_LiesStillOnAFloor, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	float gap = 0;
	float a = restlessness( (float) M_PI, (float) M_PI, true, &gap );
	EXPECT_TRUE( a < 0.05f );
	float b = restlessness( (float) M_PI / 3.0f, (float) M_PI / 4.0f, true, &gap );
	EXPECT_TRUE( b < 0.05f );
	float c = restlessness( (float) M_PI / 3.0f, (float) M_PI / 4.0f, false, &gap );
	EXPECT_TRUE( c < 0.5f );
	EXPECT_TRUE( gap < 0.01f );
	limen::physics::settings = saved;
})

// a resting ragdoll goes to sleep, every limb still for half a second
TEST(RagdollChain_GoesToSleepOnAFloor, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	bool asleep = false;
	restlessness( (float) M_PI / 3.0f, (float) M_PI / 4.0f, true, nullptr, &asleep );
	EXPECT_TRUE( asleep );
	limen::physics::settings = saved;
})

TEST(RagdollChain_AnOffsetBodyTurnsAboutItsCentre, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	limen::physics::World world;
	world.gravity = {};
	limen::Object object;
	auto& body = limen::physics::create( world, object, 1.0f, pod::Vector3f{ 1.0f, 0.0f, 0.0f } );
	limen::physics::initialize( body, pod::Sphere{ 0.2f } );
	body.angularVelocity = { 0, 0, 3.0f };
	auto start = impl::getTransform( body ).position;
	for ( int i = 0; i < 60; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	auto end = impl::getTransform( body ).position;
	EXPECT_NEAR( limen::vector::distance( start, end ), 0.0f, 0.01f ); // the centre stayed where it was
	EXPECT_TRUE( limen::vector::distance( body.transform->position, pod::Vector3f{ 0, 0, 0 } ) > 0.5f ); // it is the origin that went around it
	limen::physics::destroy( object );
	limen::physics::settings = saved;
})

// The joint with a limit about each of three axes (a Source ragdoll's)
namespace {
	struct Arm {
		limen::physics::World world;
		limen::Object objectA, objectB;
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;
		pod::Constraint* joint = NULL;
		Arm( const pod::Vector3f& lower, const pod::Vector3f& upper, bool gravity = true ) {
			world.gravity = gravity ? pod::Vector3f{ 0, -9.81f, 0 } : pod::Vector3f{ 0, 0, 0 };
			a = &limen::physics::create( world, objectA, 0.0f );
			limen::physics::initialize( *a, pod::Sphere{ 0.05f } );
			b = &limen::physics::create( world, objectB, 1.0f );
			limen::physics::initialize( *b, pod::Capsule{ 0.05f, { 0.4f, 0, 0 } } ); // an arm along x
			b->transform->position = { 0.5f, 0, 0 };
			joint = &limen::physics::constrain( *a, *b );
			limen::physics::constrainRagdoll( *joint, pod::Vector3f{ 0, 0, 0 }, lower, upper );
		}
		~Arm() { limen::physics::destroy( objectA ); limen::physics::destroy( objectB ); }
		void run( float seconds ) {
			const float dt = 1.0f / 60.0f;
			for ( int i = 0; i < (int) ( seconds / dt ); ++i ) limen::physics::substep( world, dt, limen::physics::settings.substeps );
		}
		// how far B has turned about each of its axes (the components of the rotation vector)
		pod::Vector3f turned() {
			auto q = impl::getTransform( *b ).orientation;
			if ( q.w < 0.0f ) q = q * -1.0f;
			pod::Vector3f v = { q.x, q.y, q.z };
			float s = std::sqrt( limen::vector::dot( v, v ) );
			return s > 1.0e-6f ? v * ( 2.0f * std::atan2( s, q.w ) / s ) : v * 2.0f;
		}
		float gap() { return limen::vector::distance( impl::apply( impl::getTransform( *a ), joint->ragdoll.localAnchorA ), impl::apply( impl::getTransform( *b ), joint->ragdoll.localAnchorB ) ); }
	};
}
TEST(RagdollJoint_SwingsDownToItsLimitAndStopsThere, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	// hinge about z: the arm falls until 1 radian, x and y locked
	Arm arm( { 0, 0, -1.0f }, { 0, 0, 0.5f } );
	arm.run( 3.0f );
	auto turned = arm.turned();
	EXPECT_NEAR( turned.z, -1.0f, 0.06f );
	EXPECT_TRUE( std::abs( turned.x ) < 0.03f );
	EXPECT_TRUE( std::abs( turned.y ) < 0.03f );
	EXPECT_TRUE( arm.gap() < 2.0e-3f );
	limen::physics::settings = saved;
})
TEST(RagdollJoint_LockedAxesHoldTheArmUp, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	Arm arm( { 0, 0, 0 }, { 0, 0, 0 } );
	arm.run( 3.0f );
	auto turned = arm.turned();
	EXPECT_TRUE( limen::vector::norm( turned ) < 0.03f );
	EXPECT_TRUE( arm.gap() < 2.0e-3f );
	limen::physics::settings = saved;
})
TEST(RagdollJoint_TwistStopsAtItsLimit, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	// spun about its length with only the +-0.5 radian limit about x (other two locked)
	Arm arm( { -0.5f, 0, 0 }, { 0.5f, 0, 0 }, false );
	arm.b->angularVelocity = { 8, 0, 0 };
	arm.run( 1.0f );
	auto turned = arm.turned();
	EXPECT_NEAR( turned.x, 0.5f, 0.06f );
	EXPECT_TRUE( std::abs( turned.y ) < 0.05f && std::abs( turned.z ) < 0.05f );
	EXPECT_TRUE( limen::vector::norm( arm.b->angularVelocity ) < 0.5f );
	limen::physics::settings = saved;
})
TEST(RagdollJoint_PullsAnArmThatStartsPastItsLimitBackInside, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	// built at rest, then turned 1.5 radians about z with its limit at 0.5: it has to come back
	Arm arm( { -0.5f, 0, -0.5f }, { 0.5f, 0, 0.5f }, false );
	const float start = 1.5f;
	arm.b->transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, start );
	arm.b->transform->position = pod::Vector3f{ std::cos( start ), std::sin( start ), 0 } * 0.5f;
	arm.run( 1.0f );
	EXPECT_NEAR( arm.turned().z, 0.5f, 0.06f );
	EXPECT_TRUE( arm.gap() < 2.0e-3f );
	limen::physics::settings = saved;
})

namespace {
	// two spheres a little inside each other, in no gravity: how far apart they are after a second
	float separation( uint32_t groupA, uint64_t ignoresA, uint32_t groupB, uint64_t ignoresB ) {
		limen::physics::World world;
		world.gravity = { 0, 0, 0 };
		limen::Object objectA, objectB;
		auto& a = limen::physics::create( world, objectA, 1.0f );
		auto& b = limen::physics::create( world, objectB, 1.0f );
		limen::physics::initialize( a, pod::Sphere{ 0.5f } );
		limen::physics::initialize( b, pod::Sphere{ 0.5f } );
		a.transform->position = { 0, 0, 0 };
		b.transform->position = { 0.8f, 0, 0 };
		limen::physics::setColliderCategory( a, pod::Collider::CATEGORY_RAGDOLL );
		limen::physics::setColliderCategory( b, pod::Collider::CATEGORY_RAGDOLL );
		limen::physics::setColliderMask( a, pod::Collider::MASK_RAGDOLL );
		limen::physics::setColliderMask( b, pod::Collider::MASK_RAGDOLL );
		limen::physics::setColliderGroup( a, groupA, 0, ignoresA );
		limen::physics::setColliderGroup( b, groupB, 1, ignoresB );
		const float dt = 1.0f / 60.0f;
		for ( int i = 0; i < 60; ++i ) limen::physics::substep( world, dt, limen::physics::settings.substeps );
		float distance = limen::vector::distance( impl::getTransform( a ).position, impl::getTransform( b ).position );
		limen::physics::destroy( objectA );
		limen::physics::destroy( objectB );
		return distance;
	}
}
TEST(ColliderGroup_BodiesOfOneGroupCollideUnlessOneIgnoresTheOther, {
	auto saved = limen::physics::settings;
	limen::physics::settings.solverIterations = 10; limen::physics::settings.substeps = 4; // what these are measured at (a platform's config may run fewer)
	EXPECT_TRUE( separation( 1, 0, 1, 0 ) > 0.95f ); // pushed apart: 0.5 + 0.5
	EXPECT_NEAR( separation( 1, 1ull << 1, 1, 1ull << 0 ), 0.8f, 0.01f );
	EXPECT_NEAR( separation( 1, 1ull << 1, 1, 0 ), 0.8f, 0.01f ); // one is enough
	EXPECT_TRUE( separation( 1, ~0ull, 2, ~0ull ) > 0.95f );
	limen::physics::settings = saved;
})
