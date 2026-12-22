#include <limen/utils/math/physics/ik.h>
#include <limen/utils/math/physics/spring.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;
	float dotv( const Vec& a, const Vec& b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	float lengthv( const Vec& v ) { return std::sqrt( dotv( v, v ) ); }
	Vec minus( const Vec& a, const Vec& b ) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	Vec crossv( const Vec& a, const Vec& b ) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	float distance( const Vec& a, const Vec& b ) { return lengthv( minus( a, b ) ); }
	Quat about( const Vec& axis, float angle ) { return limen::quaternion::axisAngle( axis, angle ); }

	// a limb along x: `count` joints, each a metre from the one before, with no turn
	pod::IKChain limb( size_t count ) {
		pod::IKChain chain;
		for ( size_t i = 0; i < count; ++i ) {
			pod::IKJoint joint;
			joint.position = i == 0 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 };
			chain.joints.emplace_back( joint );
		}
		return chain;
	}
	Vec endOf( const pod::IKChain& chain ) {
		limen::stl::vector<Vec> positions; limen::stl::vector<Quat> rotations;
		limen::physics::ik::forward( chain, positions, rotations );
		return positions.back();
	}
	Vec jointOf( const pod::IKChain& chain, size_t i ) {
		limen::stl::vector<Vec> positions; limen::stl::vector<Quat> rotations;
		limen::physics::ik::forward( chain, positions, rotations );
		return positions[i];
	}
}

TEST(Ik_AChainsJointsAreWhereTheirOffsetsAndTurnsPutThem, {
	auto chain = limb( 3 );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ 2, 0, 0 } ), 0.0f, 1.0e-5f );
	chain.joints[0].rotation = about( Vec{ 0, 0, 1 }, (float) M_PI * 0.5f );
	EXPECT_NEAR( distance( jointOf( chain, 1 ), Vec{ 0, 1, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ 0, 2, 0 } ), 0.0f, 1.0e-5f );
	chain.joints[1].rotation = about( Vec{ 0, 0, 1 }, (float) M_PI * 0.5f );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ -1, 1, 0 } ), 0.0f, 1.0e-5f );
})

TEST(Ik_RotationVectorsGoThereAndBack, {
	for ( auto angle : { 0.0f, 0.3f, 1.5f, 3.0f, -2.0f } ) {
		Vec axis = { 0.3f, -0.5f, 0.8f }; axis = { axis.x / lengthv( axis ), axis.y / lengthv( axis ), axis.z / lengthv( axis ) };
		Quat q = about( axis, angle );
		Quat back = limen::physics::ik::fromRotationVector( limen::physics::ik::rotationVector( q ) );
		EXPECT_NEAR( std::fabs( q.x * back.x + q.y * back.y + q.z * back.z + q.w * back.w ), 1.0f, 1.0e-5f ); // q and -q are one turn
	}
	Vec rv = limen::physics::ik::rotationVector( about( Vec{ 0, 1, 0 }, 0.7f ) );
	EXPECT_NEAR( rv.y, 0.7f, 1.0e-5f );
})

TEST(Ik_TwoBoneReachesATargetAndBendsToThePole, {
	for ( auto [pole, middle] : { std::pair<Vec, Vec>{ Vec{ 0, -1, 0 }, Vec{ 1, 0, 0 } }, std::pair<Vec, Vec>{ Vec{ 0, 1, 0 }, Vec{ 0, 1, 0 } } } ) {
		auto chain = limb( 3 );
		auto result = limen::physics::ik::solveTwoBone( chain, Vec{ 1, 1, 0 }, pole );
		EXPECT_TRUE( result.reached );
		EXPECT_NEAR( distance( endOf( chain ), Vec{ 1, 1, 0 } ), 0.0f, 1.0e-4f );
		EXPECT_NEAR( distance( jointOf( chain, 1 ), middle ), 0.0f, 1.0e-4f );
	}
})

TEST(Ik_TwoBoneKeepsItsBonesTheirLengthAndStopsAtWhatItCannotReach, {
	auto chain = limb( 3 );
	// a target out of reach: the chain is straight at it
	auto result = limen::physics::ik::solveTwoBone( chain, Vec{ 0, 5, 0 }, Vec{ 1, 0, 0 } );
	EXPECT_FALSE( result.reached );
	EXPECT_NEAR( result.error, 3.0f, 1.0e-4f );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ 0, 2, 0 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( distance( jointOf( chain, 1 ), Vec{ 0, 1, 0 } ), 0.0f, 1.0e-4f );

	size_t reached = 0, total = 0;
	for ( int i = 0; i < 64; ++i ) {
		const float a = i * 0.7f, b = i * 1.3f;
		Vec target = { std::cos( a ) * ( 0.3f + 1.6f * ( i % 7 ) / 6.0f ), std::sin( b ) * 1.1f, std::cos( b ) * std::sin( a ) * 1.2f };
		chain = limb( 3 );
		auto r = limen::physics::ik::solveTwoBone( chain, target, Vec{ std::sin( a ), 0.3f, std::cos( a ) } );
		++total;
		if ( lengthv( target ) < 1.99f && lengthv( target ) > 0.01f ) { EXPECT_TRUE( r.reached ); ++reached; }
		EXPECT_NEAR( distance( jointOf( chain, 0 ), jointOf( chain, 1 ) ), 1.0f, 1.0e-4f );
		EXPECT_NEAR( distance( jointOf( chain, 1 ), jointOf( chain, 2 ) ), 1.0f, 1.0e-4f );
	}
	EXPECT_GE( reached, (size_t) 40 );
})

// joint limits are about the turn from rest in rotation vector components, a hinge has a range
TEST(Ik_ALimitKeepsAJointInsideWhatItMayDo, {
	pod::IKJoint hinge;
	hinge.limited = true;
	hinge.minimum = { 0, 0, 0 }; hinge.maximum = { 0, 0, 2.0f };
	Quat free = about( Vec{ 0, 0, 1 }, 1.0f );
	EXPECT_NEAR( limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, free ) ).z, 1.0f, 1.0e-5f ); // inside: as it was
	EXPECT_NEAR( limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, about( Vec{ 0, 0, 1 }, 2.8f ) ) ).z, 2.0f, 1.0e-5f ); // past the end: at it
	EXPECT_NEAR( limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, about( Vec{ 0, 0, 1 }, -0.5f ) ) ).z, 0.0f, 1.0e-5f ); // the other way: it does not go
	Vec off = limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, about( Vec{ 0, 1, 0 }, 0.5f ) ) );
	EXPECT_NEAR( lengthv( off ), 0.0f, 1.0e-5f ); // and not about another axis

	// the limits are of the turn from its rest, not from nothing
	hinge.rest = about( Vec{ 0, 0, 1 }, 1.0f );
	EXPECT_NEAR( limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, about( Vec{ 0, 0, 1 }, 0.0f ) ) ).z, 1.0f, 1.0e-5f );
	EXPECT_NEAR( limen::physics::ik::rotationVector( limen::physics::ik::limit( hinge, about( Vec{ 0, 0, 1 }, 3.8f ) ) ).z, 3.0f, 1.0e-3f );
})

TEST(Ik_ALimitedJointKeepsTheEndFromTargetsItWouldNeedItToPass, {
	// the middle joint is a hinge that bends one way only (+z)
	auto chain = limb( 3 );
	chain.joints[1].limited = true;
	chain.joints[1].minimum = { 0, 0, 0 }; chain.joints[1].maximum = { 0, 0, 2.5f };
	auto bendsUp = limen::physics::ik::solveTwoBone( chain, Vec{ 1, -1, 0 }, Vec{ 0, -1, 0 } );
	EXPECT_TRUE( bendsUp.reached );
	EXPECT_NEAR( limen::physics::ik::rotationVector( chain.joints[1].rotation ).z, (float) M_PI * 0.5f, 1.0e-3f );

	chain = limb( 3 );
	chain.joints[1].limited = true;
	chain.joints[1].minimum = { 0, 0, 0 }; chain.joints[1].maximum = { 0, 0, 2.5f };
	auto bendsBack = limen::physics::ik::solveTwoBone( chain, Vec{ 1, -1, 0 }, Vec{ 0, 1, 0 } );
	EXPECT_TRUE( bendsBack.reached );
	EXPECT_NEAR( distance( jointOf( chain, 1 ), Vec{ 1, 0, 0 } ), 0.0f, 1.0e-3f );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ 1, -1, 0 } ), 0.0f, 1.0e-3f );
	EXPECT_GE( limen::physics::ik::rotationVector( chain.joints[1].rotation ).z, -1.0e-5f ); // the hinge is inside what it may do

	chain = limb( 3 );
	chain.joints[1].limited = true;
	chain.joints[1].minimum = { 0, 0, 0 }; chain.joints[1].maximum = { 0, 0, 0.5f };
	auto tooFar = limen::physics::ik::solveTwoBone( chain, Vec{ 1, 1, 0 }, Vec{ 0, -1, 0 } );
	EXPECT_FALSE( tooFar.reached );
	EXPECT_NEAR( limen::physics::ik::rotationVector( chain.joints[1].rotation ).z, 0.5f, 1.0e-3f );
	EXPECT_GE( tooFar.error, 0.3f );
})

// a hinge middle joint bends about one axis, the first joint rolls to match
TEST(Ik_AHingeInTheMiddleHasTheFirstJointRolledSoItsPlaneIsTheHinges, {
	for ( float twist : { 0.0f, 0.8f, -1.5f, 2.6f } ) {
		auto chain = limb( 3 );
		chain.joints[0].rotation = about( Vec{ 1, 0, 0 }, twist );
		chain.joints[1].limited = true;
		chain.joints[1].minimum = { 0, 0, -2.5f }; chain.joints[1].maximum = { 0, 0, 0.2f }; // it bends the negative way: flexion
		const Vec target = { 1.0f, 0.9f, 0.4f };
		auto result = limen::physics::ik::solveTwoBone( chain, target, Vec{ 0, -1, 0 } );
		EXPECT_TRUE( result.reached );
		EXPECT_NEAR( distance( endOf( chain ), target ), 0.0f, 1.0e-3f );
		Vec rv = limen::physics::ik::rotationVector( chain.joints[1].rotation );
		EXPECT_NEAR( std::fabs( rv.x ) + std::fabs( rv.y ), 0.0f, 1.0e-3f ); // about its one axis only
		EXPECT_LE( rv.z, 1.0e-4f ); // and the way it can
		EXPECT_GE( rv.z, -2.5f - 1.0e-4f );
	}
})

TEST(Ik_TheGeneralSolverReachesWhatAChainCanAndRespectsItsLimits, {
	auto chain = limb( 5 ); // four metres of it
	auto result = limen::physics::ik::solveCCD( chain, Vec{ 1.5f, 2.0f, 0.5f } );
	EXPECT_TRUE( result.reached );
	EXPECT_NEAR( distance( endOf( chain ), Vec{ 1.5f, 2.0f, 0.5f } ), 0.0f, 2.0e-4f );
	for ( size_t i = 1; i < 5; ++i ) EXPECT_NEAR( distance( jointOf( chain, i - 1 ), jointOf( chain, i ) ), i == 1 ? 0.0f + lengthv( minus( jointOf( chain, 1 ), jointOf( chain, 0 ) ) ) : 1.0f, 1.0e-4f );

	// out of reach: as near as it gets, and straight
	chain = limb( 5 );
	result = limen::physics::ik::solveCCD( chain, Vec{ 0, 10, 0 } );
	EXPECT_FALSE( result.reached );
	EXPECT_NEAR( result.error, 10.0f - 4.0f, 1.0e-2f );

	chain = limb( 5 );
	for ( size_t i = 0; i < 4; ++i ) {
		chain.joints[i].limited = true;
		chain.joints[i].minimum = { 0, 0, -0.5f }; chain.joints[i].maximum = { 0, 0, 0.5f };
	}
	result = limen::physics::ik::solveCCD( chain, Vec{ 0, 3, 0 } );
	for ( size_t i = 0; i < 4; ++i ) EXPECT_LE( std::fabs( limen::physics::ik::rotationVector( chain.joints[i].rotation ).z ), 0.5f + 1.0e-4f );
	for ( size_t i = 0; i < 4; ++i ) { Vec rv = limen::physics::ik::rotationVector( chain.joints[i].rotation ); EXPECT_NEAR( std::fabs( rv.x ) + std::fabs( rv.y ), 0.0f, 1.0e-3f ); }
	EXPECT_GE( endOf( chain ).y, 2.0f ); // it got up as far as it could
})

TEST(Ik_AWeightIsHowMuchOfTheSolutionIsUsedAndTheEndCanBeTurned, {
	auto solved = limb( 3 );
	limen::physics::ik::solveTwoBone( solved, Vec{ 1, 1, 0 }, Vec{ 0, -1, 0 } );

	auto none = limb( 3 );
	limen::physics::ik::Options zero; zero.weight = 0.0f;
	limen::physics::ik::solveTwoBone( none, Vec{ 1, 1, 0 }, Vec{ 0, -1, 0 }, zero );
	EXPECT_NEAR( distance( endOf( none ), Vec{ 2, 0, 0 } ), 0.0f, 1.0e-5f ); // the pose as it was

	auto half = limb( 3 );
	limen::physics::ik::Options middle; middle.weight = 0.5f;
	limen::physics::ik::solveTwoBone( half, Vec{ 1, 1, 0 }, Vec{ 0, -1, 0 }, middle );
	const float whole = distance( endOf( solved ), Vec{ 2, 0, 0 } ), part = distance( endOf( half ), Vec{ 2, 0, 0 } );
	EXPECT_GT( part, 0.1f * whole ); // somewhere between the two
	EXPECT_LT( part, whole );

	// the end can be turned to a rotation, as far as it is let: it is at it
	auto turned = limb( 3 );
	Quat wanted = about( Vec{ 0, 0, 1 }, 1.0f );
	limen::physics::ik::Options tip; tip.tipRotation = &wanted;
	limen::physics::ik::solveTwoBone( turned, Vec{ 1, 1, 0 }, Vec{ 0, -1, 0 }, tip );
	limen::stl::vector<Vec> positions; limen::stl::vector<Quat> rotations;
	limen::physics::ik::forward( turned, positions, rotations );
	EXPECT_NEAR( std::fabs( rotations[2].x * wanted.x + rotations[2].y * wanted.y + rotations[2].z * wanted.z + rotations[2].w * wanted.w ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( distance( positions[2], Vec{ 1, 1, 0 } ), 0.0f, 1.0e-4f ); // and the end did not move
})

namespace {
	pod::SpringFrame frame( const Vec& position, const Vec& left = { 1, 0, 0 }, const Vec& up = { 0, 1, 0 }, const Vec& forward = { 0, 0, 1 } ) {
		pod::SpringFrame f; f.position = position; f.left = left; f.up = up; f.forward = forward;
		return f;
	}
	pod::SpringBone bone() {
		pod::SpringBone b;
		b.length = 1.0f;
		return b;
	}
	float tipAngle( const pod::SpringFrame& f, const pod::SpringFrame& goal ) {
		return std::acos( std::clamp( dotv( f.forward, goal.forward ), -1.0f, 1.0f ) );
	}
	const float step = 1.0f / 120.0f;
}

TEST(Spring_ABoneAtItsGoalStaysThereUntilTheGoalMoves, {
	auto b = bone(); pod::SpringState state;
	auto goal = frame( { 1, 2, 3 } );
	limen::physics::spring::reset( b, state, goal );
	for ( int i = 0; i < 300; ++i ) {
		auto out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
		EXPECT_NEAR( distance( out.forward, goal.forward ), 0.0f, 1.0e-5f );
		EXPECT_NEAR( distance( out.position, goal.position ), 0.0f, 1.0e-6f );
	}
	EXPECT_TRUE( limen::physics::spring::still( state ) );
})

TEST(Spring_ATipThatIsPulledAwayComesBackAndSettles, {
	auto b = bone(); pod::SpringState state;
	auto goal = frame( { 0, 0, 0 } );
	limen::physics::spring::reset( b, state, goal );
	state.tip.x += 0.3f;
	float first = distance( state.tip, Vec{ 0, 0, 1 } ), worst = first;
	for ( int i = 0; i < 120 * 6; ++i ) {
		limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
		worst = std::max( worst, distance( state.tip, Vec{ 0, 0, 1 } ) );
	}
	EXPECT_LE( worst, first * 1.05f );
	EXPECT_NEAR( distance( state.tip, Vec{ 0, 0, 1 } ), 0.0f, 1.0e-3f ); // and it is back
	EXPECT_TRUE( limen::physics::spring::still( state, 1.0e-3f ) );
})

TEST(Spring_GravityMakesTheTipSagByWhatItsStiffnessHoldsAgainst, {
	auto b = bone(); b.gravity = 9.81f; b.pitchStiffness = 100.0f; b.pitchDamping = 8.0f;
	pod::SpringState state;
	auto goal = frame( { 0, 0, 0 } );
	limen::physics::spring::reset( b, state, goal );
	for ( int i = 0; i < 120 * 10; ++i ) limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
	EXPECT_NEAR( state.tip.y, -9.81f / 100.0f, 2.0e-3f ); // g / k
	EXPECT_NEAR( state.tip.x, 0.0f, 1.0e-4f );
})

TEST(Spring_ALengthConstraintKeepsTheBoneItsLengthWhateverTheGoalDoes, {
	auto b = bone(); b.flags |= pod::SpringBone::LENGTH; b.length = 0.4f; b.gravity = 5.0f;
	pod::SpringState state;
	auto goal = frame( { 0, 0, 0 } );
	limen::physics::spring::reset( b, state, goal );
	for ( int i = 0; i < 600; ++i ) {
		goal.position = { std::sin( i * 0.07f ) * 0.5f, std::cos( i * 0.05f ) * 0.3f, std::sin( i * 0.11f ) * 0.2f };
		limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
		EXPECT_NEAR( distance( state.tip, goal.position ), 0.4f, 1.0e-4f );
	}
})

TEST(Spring_TheConstraintsKeepTheTipWithinItsLimits, {
	auto goal = frame( { 0, 0, 0 } );
	// the yaw is held to nothing: the tip cannot go sideways
	{
		auto b = bone(); b.flags |= pod::SpringBone::YAW; b.minYaw = b.maxYaw = 0.0f; pod::SpringState state;
		limen::physics::spring::reset( b, state, goal );
		state.tip.x += 0.5f; state.tipVelocity.x = 3.0f;
		for ( int i = 0; i < 60; ++i ) {
			limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
			EXPECT_NEAR( state.tip.x, 0.0f, 1.0e-4f );
		}
	}
	// the pitch is held to a range
	{
		auto b = bone(); b.flags |= pod::SpringBone::PITCH; b.minPitch = -0.1f; b.maxPitch = 0.2f; b.gravity = 20.0f; b.pitchStiffness = 20.0f; pod::SpringState state;
		limen::physics::spring::reset( b, state, goal );
		for ( int i = 0; i < 240; ++i ) {
			limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
			EXPECT_GE( std::atan2( state.tip.y, state.tip.z ), -0.1f - 1.0e-3f );
		}
		EXPECT_NEAR( std::atan2( state.tip.y, state.tip.z ), -0.1f, 5.0e-3f );
	}
	// the angle from the goal is held
	{
		auto b = bone(); b.flags |= pod::SpringBone::ANGLE; b.angleLimit = 0.3f; b.gravity = 40.0f; pod::SpringState state;
		limen::physics::spring::reset( b, state, goal );
		for ( int i = 0; i < 240; ++i ) {
			auto out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
			EXPECT_LE( tipAngle( out, goal ), 0.3f + 2.0e-3f );
		}
	}
})

TEST(Spring_ABoneIsBuiltPointingAtItsTipWithAFrameThatIsOrthonormalAndAsHandedAsItsAxes, {
	// a mirrored model's bone has a left handed (left, up, forward) set, goal is that set turned in the world
	for ( bool mirrored : { false, true } ) {
		auto b = bone();
		pod::SpringFrame goal;
		if ( mirrored ) { b.left = { 0, 0, 1 }; b.up = { -1, 0, 0 }; b.forward = { 0, 1, 0 }; }
		goal.left = b.left; goal.up = b.up; goal.forward = b.forward;
		const float handed = dotv( crossv( goal.up, goal.forward ), goal.left );
		pod::SpringState state;
		limen::physics::spring::reset( b, state, goal );
		state.tip = { 0.3f, 0.5f, -0.4f }; state.tipVelocity = { 1, -1, 2 };
		for ( int i = 0; i < 30; ++i ) {
			auto out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
			EXPECT_NEAR( lengthv( out.left ), 1.0f, 1.0e-4f ); EXPECT_NEAR( lengthv( out.up ), 1.0f, 1.0e-4f ); EXPECT_NEAR( lengthv( out.forward ), 1.0f, 1.0e-4f );
			EXPECT_NEAR( dotv( out.left, out.up ), 0.0f, 1.0e-4f ); EXPECT_NEAR( dotv( out.up, out.forward ), 0.0f, 1.0e-4f ); EXPECT_NEAR( dotv( out.left, out.forward ), 0.0f, 1.0e-4f );
			EXPECT_NEAR( dotv( crossv( out.up, out.forward ), out.left ), handed, 1.0e-3f );
			EXPECT_NEAR( distance( out.forward, limen::vector::normalize( minus( state.tip, goal.position ) ) ), 0.0f, 1.0e-3f ); // pointing at the tip
		}
	}
})

TEST(Spring_AGoalThatMovesWildlyDoesNotBlowTheBoneUp, {
	auto b = bone(); b.gravity = 9.81f; b.yawStiffness = b.pitchStiffness = b.alongStiffness = 400.0f; b.yawDamping = b.pitchDamping = b.alongDamping = 12.0f;
	pod::SpringState state;
	auto goal = frame( { 0, 0, 0 } );
	limen::physics::spring::reset( b, state, goal );
	for ( int i = 0; i < 120 * 10; ++i ) {
		goal.position = { std::sin( i * step * 31.0f ), std::cos( i * step * 17.0f ) * 0.5f, 0.0f }; // a metre shaken five times a second
		auto out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
		EXPECT_LE( distance( state.tip, goal.position ), 6.0f );
		EXPECT_TRUE( limen::vector::isValid( out.forward ) );
	}
})

TEST(Spring_TheBaseOfABoneLagsBehindTheGoalWithinItsLimits, {
	auto b = bone(); b.flags = pod::SpringBone::BASE; b.baseStiffness = 40.0f; b.baseDamping = 6.0f;
	b.baseMinimum = { -0.1f, -0.1f, -0.1f }; b.baseMaximum = { 0.1f, 0.1f, 0.1f };
	pod::SpringState state;
	auto goal = frame( { 0, 0, 0 } );
	limen::physics::spring::reset( b, state, goal );
	goal.position = { 1, 0, 0 };
	auto out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
	EXPECT_LE( std::fabs( out.position.x - goal.position.x ), 0.1f + 1.0e-4f );
	EXPECT_LT( out.position.x, goal.position.x ); // it is behind
	for ( int i = 0; i < 360; ++i ) out = limen::physics::spring::step( b, state, goal, 1.0f, Vec{ 0, -1, 0 }, step );
	EXPECT_NEAR( out.position.x, 1.0f, 1.0e-3f );
})

// colliders: a sphere or a capsule that a point is kept out of (or in)
TEST(Spring_AColliderKeepsAPointOutOfItsShapeByTheNearestWay, {
	pod::SpringCollider sphere; sphere.head = { 0, 0, 0 }; sphere.radius = 1.0f;
	Vec point = { 0.5f, 0, 0 };
	Vec normal = {};
	EXPECT_TRUE( limen::physics::spring::collide( point, 0.0f, &sphere, 1, &normal ) );
	EXPECT_NEAR( distance( point, Vec{ 1, 0, 0 } ), 0.0f, 1.0e-5f ); // out of it, along the way it was nearest
	EXPECT_NEAR( distance( normal, Vec{ 1, 0, 0 } ), 0.0f, 1.0e-5f );
	Vec outside = { 2, 0, 0 };
	EXPECT_FALSE( limen::physics::spring::collide( outside, 0.0f, &sphere, 1 ) ); // outside: left alone
	Vec thick = { 1.2f, 0, 0 };
	EXPECT_TRUE( limen::physics::spring::collide( thick, 0.5f, &sphere, 1 ) );
	EXPECT_NEAR( thick.x, 1.5f, 1.0e-5f );

	pod::SpringCollider capsule; capsule.capsule = true; capsule.head = { 0, 0, 0 }; capsule.tail = { 0, 2, 0 }; capsule.radius = 0.5f;
	Vec beside = { 0.2f, 1.0f, 0 };
	EXPECT_TRUE( limen::physics::spring::collide( beside, 0.0f, &capsule, 1 ) );
	EXPECT_NEAR( distance( beside, Vec{ 0.5f, 1.0f, 0 } ), 0.0f, 1.0e-5f );
	Vec cap = { 0.0f, 2.2f, 0 }; // past the end: out of the cap
	EXPECT_TRUE( limen::physics::spring::collide( cap, 0.0f, &capsule, 1 ) );
	EXPECT_NEAR( distance( cap, Vec{ 0, 2.5f, 0 } ), 0.0f, 1.0e-5f );

	pod::SpringCollider room = sphere; room.inside = true; // a point that is kept inside
	Vec far = { 3, 0, 0 };
	EXPECT_TRUE( limen::physics::spring::collide( far, 0.0f, &room, 1 ) );
	EXPECT_NEAR( distance( far, Vec{ 1, 0, 0 } ), 0.0f, 1.0e-5f );
	Vec in = { 0.3f, 0, 0 };
	EXPECT_FALSE( limen::physics::spring::collide( in, 0.0f, &room, 1 ) );
})

TEST(Spring_ATailKeepsItsLengthAndHangsWhereItsPullsBalance, {
	pod::SpringLink link; link.stiffness = 1.0f; link.gravity = 1.0f; link.drag = 0.4f;
	pod::SpringTail tail;
	const Vec origin = { 0, 0, 0 }, direction = { 0, 0, 1 };
	Vec at = {};
	for ( int i = 0; i < 600; ++i ) {
		at = limen::physics::spring::step( link, tail, origin, direction, 0.5f, NULL, 0, 1.0f / 60.0f );
		EXPECT_NEAR( lengthv( at ), 0.5f, 1.0e-4f );
	}
	EXPECT_NEAR( distance( at, Vec{ 0, -0.5f * std::sqrt( 0.5f ), 0.5f * std::sqrt( 0.5f ) } ), 0.0f, 2.0e-3f );

	// with a collider in the way of where it would hang it is kept out
	pod::SpringCollider block; block.head = { 0, -0.35f, 0.35f }; block.radius = 0.15f;
	pod::SpringTail blocked;
	for ( int i = 0; i < 600; ++i ) at = limen::physics::spring::step( link, blocked, origin, direction, 0.5f, &block, 1, 1.0f / 60.0f );
	EXPECT_GE( distance( at, block.head ), block.radius - 2.0e-3f );
	EXPECT_NEAR( lengthv( at ), 0.5f, 1.0e-3f );

	// no pull and no gravity: it keeps going where it was going, less its drag, until it stops
	pod::SpringLink free; free.stiffness = 0.0f; free.gravity = 0.0f; free.drag = 0.2f;
	pod::SpringTail drift;
	limen::physics::spring::reset( drift, { 0, 0, 0.5f } );
	drift.previous = { 0, -0.01f, 0.5f }; // it was moving up
	Vec first = limen::physics::spring::step( free, drift, origin, direction, 0.5f, NULL, 0, 1.0f / 60.0f );
	EXPECT_GT( first.y, 0.0f );
})
