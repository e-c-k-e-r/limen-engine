#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solveWeldConstraint( pod::Constraint& constraint, float dt ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	auto& joint = constraint.weld;

	// solve linearly
	impl::solveBallSocketConstraint( constraint, dt );

	// solve angularly
	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto waA = limen::quaternion::rotate( tA.orientation, joint.localAxisA );
	auto waB = limen::quaternion::rotate( tB.orientation, joint.localAxisB );

	auto wrA = limen::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
	auto wrB = limen::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

	auto relAngularVel = b.angularVelocity - a.angularVelocity;
	auto angularError = limen::vector::cross(waA, waB) + limen::vector::cross(wrA, wrB);

	pod::Matrix3f K = {};
	pod::Vector3f axes[3] = { {1,0,0}, {0,1,0}, {0,0,1} };
	for ( auto i = 0; i < 3; ++i ) {
		for ( auto j = 0; j < 3; ++j ) {
			K(i, j) = impl::computeAngularMassMatrixLine( ctxA, ctxB, axes[i], axes[j]);
		}
		K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
	}

	auto bias = angularError * (limen::physics::settings.baumgarteCorrectionPercent / dt);
	auto rhs = -(relAngularVel + bias);
	auto impulse = limen::matrix::multiply( limen::matrix::inverse(K), rhs );
	
	joint.accumulatedAngularImpulse += impulse;

	if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulse );
	if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulse );
}

pod::Constraint& limen::physics::constrainWeld( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& a ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto axis = limen::vector::normalize( a );
	auto tangent = limen::vector::normalize( impl::computeTangent(axis) );

	auto invqA = limen::quaternion::inverse( tA.orientation );
	auto invqB = limen::quaternion::inverse( tB.orientation );

	auto& joint = constraint.weld;
	constraint.type = pod::ConstraintType::WELD;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );

	joint.localAxisA = limen::quaternion::rotate( invqA, axis );
	joint.localAxisB = limen::quaternion::rotate( invqB, axis );

	joint.localReferenceAxisA = limen::quaternion::rotate( invqA, tangent );
	joint.localReferenceAxisB = limen::quaternion::rotate( invqB, tangent );

	joint.accumulatedLinearImpulse = {};
	joint.accumulatedAngularImpulse = {};

	return constraint;
}

void impl::drawWeld( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

}