#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

namespace {
	struct Limits {
		pod::Vector3f swingAxis;
		pod::Vector3f twistAxis;
		float swingError = 0.0f;
		float twistError = 0.0f;
		bool swingActive = false;
		bool twistActive = false;
	};
	Limits measure( pod::Constraint& constraint ) {
		auto& joint = constraint.coneTwist;
		auto& a = *constraint.a;
		auto& b = *constraint.b;

		Limits limits;

		auto tA = impl::getTransform( a );
		auto tB = impl::getTransform( b );

		auto taA = limen::quaternion::rotate( tA.orientation, joint.localTwistAxisA );
		auto taB = limen::quaternion::rotate( tB.orientation, joint.localTwistAxisB );

		auto raA = limen::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
		auto raB = limen::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

		// swing
		auto swingAxis = limen::vector::cross( taA, taB );
		float swingLength2 = limen::vector::dot( swingAxis, swingAxis );
		if ( swingLength2 > EPS2 ) {
			limits.swingAxis = swingAxis / std::sqrt( swingLength2 );
			float dot = limen::vector::dot( taA, taB );
			float swingAngle = std::atan2( std::sqrt(swingLength2), dot );

			if ( swingAngle > joint.swingLimit ) {
				limits.swingError = std::min( swingAngle - joint.swingLimit, limen::physics::settings.maxAngularCorrection );
				limits.swingActive = true;
			}
		}

		// twist
		limits.twistAxis = taA;
		float proj = limen::vector::dot( raB, limits.twistAxis );
		pod::Vector3f refB_projected = raB - (limits.twistAxis * proj);

		float refBLength2 = limen::vector::dot(refB_projected, refB_projected);
		if ( refBLength2 > EPS2 ) {
			refB_projected = refB_projected / std::sqrt(refBLength2);
			pod::Vector3f crossRef = limen::vector::cross( raA, refB_projected );
			float sinTheta = limen::vector::dot( crossRef, limits.twistAxis );
			float cosTheta = limen::vector::dot( raA, refB_projected );
			float twistAngle = std::atan2( sinTheta, cosTheta );

			if ( twistAngle > joint.twistLimit ) {
				limits.twistError = std::min( twistAngle - joint.twistLimit, limen::physics::settings.maxAngularCorrection );
				limits.twistActive = true;
			} else if ( twistAngle < -joint.twistLimit ) {
				limits.twistError = std::max( twistAngle + joint.twistLimit, -limen::physics::settings.maxAngularCorrection );
				limits.twistActive = true;
			}
		}
		return limits;
	}
}

void impl::solveConeTwistConstraint( pod::Constraint& constraint, float dt ) {
	auto& joint = constraint.coneTwist;
	auto& a = *constraint.a;
	auto& b = *constraint.b;

	// solve linearly
	impl::solveBallSocketConstraint( constraint, dt );
	
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto relAngularVel = b.angularVelocity - a.angularVelocity;

	auto limits = measure( constraint );
	auto swingAxis = limits.swingAxis;
	auto twistAxis = limits.twistAxis;
	bool swingActive = limits.swingActive;
	bool twistActive = limits.twistActive;
	float correction = limen::physics::settings.ngsPositionSolver ? 0.0f : limen::physics::settings.baumgarteCorrectionPercent / dt;
	float swingError = limits.swingError;
	float twistError = limits.twistError;
	if ( !swingActive ) joint.accumulatedAngularImpulse.x = 0.0f;
	if ( !twistActive ) joint.accumulatedAngularImpulse.y = 0.0f;

	// block solve
	if ( swingActive && twistActive ) {
		pod::Vector3f axes[2] = { swingAxis, twistAxis };
		pod::Matrix2f K = {};
		for ( auto i = 0; i < 2; ++i ) {
			for ( auto j = 0; j < 2; ++j ) {
				K(i, j) = impl::computeAngularMassMatrixLine( ctxA, ctxB, axes[i], axes[j]);
			}
			K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
		}

		pod::Matrix2f Kinv = limen::matrix::inverse( K );
		pod::Vector2f rhs = {
			-(limen::vector::dot(relAngularVel, swingAxis) + (correction * swingError)),
			-(limen::vector::dot(relAngularVel, twistAxis) + (correction * twistError)),
		};
		pod::Vector2f impulse = limen::matrix::multiply( Kinv, rhs );

		float unconstrainedSwing = joint.accumulatedAngularImpulse.x + impulse[0];
		float unconstrainedTwist = joint.accumulatedAngularImpulse.y + impulse[1];

		bool swingValid = ( unconstrainedSwing <= 0.0f );
		bool twistValid = ( twistError > 0.0f ) ? ( unconstrainedTwist <= 0.0f ) : ( unconstrainedTwist >= 0.0f );

		if ( swingValid && twistValid ) {
			float swingDelta = unconstrainedSwing - joint.accumulatedAngularImpulse.x;
			float twistDelta = unconstrainedTwist - joint.accumulatedAngularImpulse.y;

			joint.accumulatedAngularImpulse.x = unconstrainedSwing;
			joint.accumulatedAngularImpulse.y = unconstrainedTwist;

			auto impulseVector = (swingAxis * swingDelta) + (twistAxis * twistDelta);
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulseVector );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulseVector );

			return;
		}
	}

	// swing fallback: solve 1D
	if ( swingActive ) {
		float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, swingAxis, swingAxis );
		if ( invMassN > EPS ) {

			float bias = correction * swingError;
			float j = -(limen::vector::dot(relAngularVel, swingAxis) + bias) / invMassN;
			auto impulse = swingAxis * impl::accumulateImpulseTo( j, joint.accumulatedAngularImpulse.x, -FLT_MAX, 0.0f );
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulse );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulse );
		}
	}

	// twist fallback: solve 1D
	if ( twistActive ) {
		float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, twistAxis, twistAxis );
		if ( invMassN > EPS ) {

			float bias = correction * twistError;
			float j = -(limen::vector::dot(relAngularVel, twistAxis) + bias) / invMassN;
			float min = (twistError > 0.0f) ? -FLT_MAX : 0.0f;
			float max = (twistError > 0.0f) ? 0.0f : FLT_MAX;
			auto impulse = twistAxis * impl::accumulateImpulseTo( j, joint.accumulatedAngularImpulse.y, min, max );
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulse );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulse );
		}
	}
}

// turns the bodies back inside the limits, a fraction each call (the anchors are brought together by solveBallSocketPosition)
void impl::solveConeTwistPosition( pod::Constraint& constraint ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return;

	impl::solveBallSocketPosition( constraint );

	auto limits = measure( constraint );
	for ( auto pass = 0; pass < 2; ++pass ) {
		bool active = pass == 0 ? limits.swingActive : limits.twistActive;
		if ( !active ) continue;
		auto axis = pass == 0 ? limits.swingAxis : limits.twistAxis;
		float error = pass == 0 ? limits.swingError : limits.twistError;
		float invMassN = impl::computeAngularMassMatrixLine( impl::solverBodyContext( a ), impl::solverBodyContext( b ), axis, axis );
		if ( invMassN <= EPS ) continue;
		impl::applyAngularPositionImpulseTo( a, b, axis * ( -error * limen::physics::settings.baumgarteCorrectionPercent / invMassN ) );
	}
}

pod::Constraint& limen::physics::constrainConeTwist( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& a, float swingLimit, float twistLimit ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto axis = limen::vector::normalize( a );
	auto tangent = limen::vector::normalize( impl::computeTangent( axis ) );

	auto invqA = limen::quaternion::inverse( tA.orientation );
	auto invqB = limen::quaternion::inverse( tB.orientation );

	auto& joint = constraint.coneTwist;
	constraint.type = pod::ConstraintType::CONE_TWIST;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );
	
	joint.accumulatedImpulse = {};
	joint.accumulatedAngularImpulse = {};

	joint.localTwistAxisA = limen::quaternion::rotate( invqA, axis );
	joint.localTwistAxisB = limen::quaternion::rotate( invqB, axis );

	joint.localReferenceAxisA = limen::quaternion::rotate( invqA, tangent );
	joint.localReferenceAxisB = limen::quaternion::rotate( invqB, tangent );

	joint.swingLimit = swingLimit;
	joint.twistLimit = twistLimit;

	return constraint;
}


void impl::drawConeTwist( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

	const auto& joint = constraint.coneTwist;
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto pA = impl::apply( tA, joint.localAnchorA );
	auto pB = impl::apply( tB, joint.localAnchorB );

	auto taA = limen::quaternion::rotate( tA.orientation, joint.localTwistAxisA );
	auto taB = limen::quaternion::rotate( tB.orientation, joint.localTwistAxisB );

	auto raA = limen::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
	auto raB = limen::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

	limen::debug::drawLine( pA, pB, pod::Vector4f{ 1, 1, 0, 1 } ); // yellow

	float axisLength = 0.5f;
	limen::debug::drawLine( pA, pA + taA * axisLength, pod::Vector4f{ 1, 0, 1, 1 } ); // pink
	limen::debug::drawLine( pB, pB + taB * axisLength, pod::Vector4f{ 1, 0, 1, 1 } );

	float refLength = 0.25f;
	limen::debug::drawLine( pA, pA + raA * refLength, pod::Vector4f{ 0, 1, 1, 1 } ); // cyan
	limen::debug::drawLine( pB, pB + raB * refLength, pod::Vector4f{ 0, 1, 1, 1 } );
}