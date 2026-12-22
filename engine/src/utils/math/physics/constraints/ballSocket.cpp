#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solveBallSocketConstraint( pod::Constraint& constraint, float dt ) {
	auto& joint = constraint.ballSocket;
	auto& a = *constraint.a;
	auto& b = *constraint.b;

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto rA = limen::quaternion::rotate( tA.orientation, joint.localAnchorA * tA.scale );
	auto rB = limen::quaternion::rotate( tB.orientation, joint.localAnchorB * tB.scale );

	pod::Matrix3f K = {};
	pod::Vector3f axes[3] = { {1,0,0}, {0,1,0}, {0,0,1} };
	for ( auto i = 0; i < 3; ++i ) {
		auto rowI = pod::JacobianRow{ rA, rB, axes[i] };
		for ( auto j = 0; j < 3; ++j ) {
			auto rowJ = pod::JacobianRow{ rA, rB, axes[j] };
			K(i, j) = impl::computeMassMatrixLine( ctxA, ctxB, rowI, rowJ );
		}

		K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
	}

	auto pA = tA.position + rA;
	auto pB = tB.position + rB;

	auto vA = a.velocity + limen::vector::cross(a.angularVelocity, rA);
	auto vB = b.velocity + limen::vector::cross(b.angularVelocity, rB);
	
	auto relativeVelocity = vB - vA;
	auto positionError = pB - pA;

	pod::Matrix3f Kinv = limen::matrix::inverse( K );
	pod::Vector3f bias = limen::physics::settings.ngsPositionSolver ? pod::Vector3f{} : positionError * (limen::physics::settings.baumgarteCorrectionPercent / dt);
	pod::Vector3f rhs = -(relativeVelocity + bias);

	pod::Vector3f impulse = limen::matrix::multiply( Kinv, rhs );
	impl::applyImpulseTo( a, b, rA, rB, impulse, joint.accumulatedImpulse );
}

// moves the bodies so that the two anchors meet, a fraction of the way each time it is called
void impl::solveBallSocketPosition( pod::Constraint& constraint ) {
	auto& joint = constraint.ballSocket;
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return;

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto rA = limen::quaternion::rotate( tA.orientation, joint.localAnchorA * tA.scale );
	auto rB = limen::quaternion::rotate( tB.orientation, joint.localAnchorB * tB.scale );

	auto error = ( tB.position + rB ) - ( tA.position + rA );
	if ( limen::vector::magnitude( error ) <= EPS2 ) return;

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	pod::Matrix3f K = {};
	pod::Vector3f axes[3] = { {1,0,0}, {0,1,0}, {0,0,1} };
	for ( auto i = 0; i < 3; ++i ) {
		auto rowI = pod::JacobianRow{ rA, rB, axes[i] };
		for ( auto j = 0; j < 3; ++j ) {
			auto rowJ = pod::JacobianRow{ rA, rB, axes[j] };
			K(i, j) = impl::computeMassMatrixLine( ctxA, ctxB, rowI, rowJ );
		}
		K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
	}

	impl::applyPositionImpulseTo( a, b, rA, rB, limen::matrix::multiply( limen::matrix::inverse( K ), error * -limen::physics::settings.baumgarteCorrectionPercent ) );
}

pod::Constraint& limen::physics::constrainBallSocket( pod::Constraint& constraint, const pod::Vector3f& p ) {
	auto& joint = constraint.ballSocket;

	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	constraint.type = pod::ConstraintType::BALL_AND_SOCKET;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );
	joint.accumulatedImpulse = {};

	return constraint;
}

void impl::drawBallSocket( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

	const auto& joint = constraint.ballSocket;
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto pA = impl::apply( tA, joint.localAnchorA );
	auto pB = impl::apply( tB, joint.localAnchorB );

	limen::debug::drawLine( tA.position, pA );
	limen::debug::drawLine( tB.position, pB );

	limen::debug::drawLine( pA, pB );

	// crosshair
	float size = 0.1f;
	limen::debug::drawLine( pA - pod::Vector3f{size, 0.0f, 0.0f}, pA + pod::Vector3f{size, 0.0f, 0.0f} );
	limen::debug::drawLine( pA - pod::Vector3f{0.0f, size, 0.0f}, pA + pod::Vector3f{0.0f, size, 0.0f} );
	limen::debug::drawLine( pA - pod::Vector3f{0.0f, 0.0f, size}, pA + pod::Vector3f{0.0f, 0.0f, size} );
}