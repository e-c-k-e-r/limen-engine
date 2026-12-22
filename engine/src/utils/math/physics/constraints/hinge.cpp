#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solveHingeConstraint( pod::Constraint& constraint, float dt ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	auto& joint = constraint.hinge;
	auto& motor = constraint.motor;

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	// solve linearly first
	impl::solveBallSocketConstraint( constraint, dt );

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto waA = limen::quaternion::rotate( tA.orientation, joint.localAxisA );
	auto waB = limen::quaternion::rotate( tB.orientation, joint.localAxisB );
	auto angularError = limen::vector::cross( waA, waB );

	pod::Vector3f tangents[2];
	tangents[0] = impl::computeTangent( waA );
	tangents[1] = limen::vector::cross( waA, tangents[0] );

	auto relAngularVel = b.angularVelocity - a.angularVelocity;

	pod::Matrix2f K = {};
	for ( auto i = 0; i < 2; ++i ) {
		for ( auto j = 0; j < 2; ++j ) {
			K(i, j) = impl::computeAngularMassMatrixLine( ctxA, ctxB, tangents[i], tangents[j]);
		}
		K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
	}

	pod::Matrix2f Kinv = limen::matrix::inverse(K);
	pod::Vector2f rhs = {};
	FOR_EACH( 2, {
		rhs[i] = -(limen::vector::dot(relAngularVel, tangents[i]) + (limen::physics::settings.baumgarteCorrectionPercent / dt) * limen::vector::dot(angularError, tangents[i]));
	});

	pod::Vector2f impulse = limen::matrix::multiply(Kinv, rhs);

	for ( auto i = 0; i < 2; ++i ) {
		auto jDelta = impl::accumulateImpulseTo( impulse[i], joint.accumulatedAngularImpulse[i] );
		auto j = tangents[i] * jDelta;
		if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, j );
		if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, j );
	}

	if ( motor.enabled ) {
		impl::solve1DAngularMotor( a, b, waA, motor.targetVelocity, motor.maxMotorTorque, motor.accumulatedMotorImpulse, dt );
	}
}

pod::Constraint& limen::physics::constrainHinge( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& a ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );
	auto axis = limen::vector::normalize( a );

	auto& joint = constraint.hinge;
	constraint.type = pod::ConstraintType::HINGE;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );
	joint.accumulatedImpulse = {};
	joint.localAxisA = limen::quaternion::rotate( limen::quaternion::inverse( tA.orientation ), axis );
	joint.localAxisB = limen::quaternion::rotate( limen::quaternion::inverse( tB.orientation ), axis );
	joint.accumulatedAngularImpulse = {};

	return constraint;
}

void impl::drawHinge( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

	const auto& joint = constraint.hinge;
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto pA = impl::apply( tA, joint.localAnchorA );
	auto pB = impl::apply( tB, joint.localAnchorB );

	auto aA = limen::quaternion::rotate( tA.orientation, joint.localAxisA );
	auto aB = limen::quaternion::rotate( tB.orientation, joint.localAxisB );

	limen::debug::drawLine( pA, pB );

	float pin = 0.5f;
	limen::debug::drawLine( pA - pod::Vector3f{aA.x * pin, aA.y * pin, aA.z * pin}, pA + pod::Vector3f{aA.x * pin, aA.y * pin, aA.z * pin} );
	limen::debug::drawLine( pB - pod::Vector3f{aB.x * pin, aB.y * pin, aB.z * pin}, pB + pod::Vector3f{aB.x * pin, aB.y * pin, aB.z * pin} );
}