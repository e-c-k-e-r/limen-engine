#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solveSliderConstraint( pod::Constraint& constraint, float dt ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	auto& joint = constraint.slider;
	auto& motor = constraint.motor;

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto rA = limen::quaternion::rotate( tA.orientation, joint.localAnchorA * tA.scale );
	auto rB = limen::quaternion::rotate( tB.orientation, joint.localAnchorB * tB.scale );

	auto pA = tA.position + rA;
	auto pB = tB.position + rB;

	auto waA = limen::quaternion::rotate( tA.orientation, joint.localAxisA );
	auto waB = limen::quaternion::rotate( tB.orientation, joint.localAxisB );
	
	auto wrA = limen::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
	auto wrB = limen::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto relAngularVel = b.angularVelocity - a.angularVelocity;

	auto vA = a.velocity + limen::vector::cross(a.angularVelocity, rA);
	auto vB = b.velocity + limen::vector::cross(b.angularVelocity, rB);
	
	auto relVel = vB - vA;
	auto angularError = limen::vector::cross(waA, waB) + limen::vector::cross(wrA, wrB);
	auto positionError = pB - pA;

	{
		// constrain only the two tangential axes, leaving free spin about the slider axis
		pod::Vector3f t1 = wrA;
		pod::Vector3f t2 = limen::vector::normalize( limen::vector::cross( waA, wrA ) );

		pod::Vector3f axes[2] = { t1, t2 };
		pod::Matrix2f K = {};
		for ( auto i = 0; i < 2; ++i ) {
			for ( auto j = 0; j < 2; ++j ) {
				K(i, j) = impl::computeAngularMassMatrixLine( ctxA, ctxB, axes[i], axes[j]);
			}
			K(i,i) += limen::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
		}

		pod::Matrix2f Kinv = limen::matrix::inverse( K );
		pod::Vector2f rhs = {
			-(limen::vector::dot(relAngularVel, t1) + limen::vector::dot(angularError, t1) * (limen::physics::settings.baumgarteCorrectionPercent / dt)),
			-(limen::vector::dot(relAngularVel, t2) + limen::vector::dot(angularError, t2) * (limen::physics::settings.baumgarteCorrectionPercent / dt))
		};

		pod::Vector2f impulse = limen::matrix::multiply( Kinv, rhs );
		joint.accumulatedAngularImpulse.x += impulse.x;
		joint.accumulatedAngularImpulse.y += impulse.y;

		pod::Vector3f totalImpulse = t1 * impulse.x + t2 * impulse.y;
		if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, totalImpulse );
		if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, totalImpulse );
	}
	{
		pod::Vector3f t1 = wrA;
		pod::Vector3f t2 = limen::vector::cross( waA, wrA );

		pod::Vector3f axes[2] = { t1, t2 };
		pod::Matrix2f K = {};
		for ( auto i = 0; i < 2; ++i ) {
			auto rowI = pod::JacobianRow{ rA, rB, axes[i] };
			for ( auto j = 0; j < 2; ++j ) {
				auto rowJ = pod::JacobianRow{ rA, rB, axes[j] };
				K(i, j) = impl::computeMassMatrixLine( ctxA, ctxB, rowI, rowJ );
			}
		}

		pod::Matrix2f Kinv = limen::matrix::inverse( K );
		pod::Vector2f rhs = {
			-(limen::vector::dot(relVel, t1) + (limen::vector::dot(positionError, t1) * (limen::physics::settings.baumgarteCorrectionPercent / dt))),
			-(limen::vector::dot(relVel, t2) + (limen::vector::dot(positionError, t2) * (limen::physics::settings.baumgarteCorrectionPercent / dt)))
		};

		pod::Vector2f impulse = limen::matrix::multiply( Kinv, rhs );
		joint.accumulatedLinearImpulse += impulse;

		for( int i = 0; i < 2; i++ ) {
			impl::applyImpulseTo( a, b, rA, rB, axes[i], impulse[i], joint.accumulatedLinearImpulse[i] );
		}
	}

	if ( motor.enabled ) {
		impl::solve1DLinearMotor( a, b, rA, rB, waA, motor.targetVelocity, motor.maxMotorForce, motor.accumulatedMotorImpulse, dt );
	}

	float currentDist = limen::vector::dot( positionError, waA );
	if ( currentDist < joint.lowerLimit || currentDist > joint.upperLimit ) {
		float invMassN = impl::computeEffectiveMass( a, b, rA, rB, waA );
		if ( invMassN > EPS ) {

			float limitError = (currentDist < joint.lowerLimit) ? (currentDist - joint.lowerLimit) : (currentDist - joint.upperLimit);
			float bias = (limen::physics::settings.baumgarteCorrectionPercent / dt) * limitError;
			float j = -(limen::vector::dot(relVel, waA) + bias) / invMassN;

			float min = ( currentDist < joint.lowerLimit ) ? 0.0f : -FLT_MAX;
			float max = ( currentDist < joint.lowerLimit ) ? FLT_MAX : 0.0f;
			impl::applyImpulseTo( a, b, rA, rB, waA, j, joint.accumulatedLimitImpulse, min, max );
		}
	}
}

pod::Constraint& limen::physics::constrainSlider( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& a, float lowerLimit, float upperLimit ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto axis = limen::vector::normalize( a);
	auto tangent = limen::vector::normalize( impl::computeTangent(axis) );

	auto invqA = limen::quaternion::inverse( tA.orientation );
	auto invqB = limen::quaternion::inverse( tB.orientation );

	auto& joint = constraint.slider;
	constraint.type = pod::ConstraintType::SLIDER;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );

	joint.localAxisA = limen::quaternion::rotate( invqA, axis );
	joint.localAxisB = limen::quaternion::rotate( invqB, axis );

	joint.localReferenceAxisA = limen::quaternion::rotate( invqA, tangent );
	joint.localReferenceAxisB = limen::quaternion::rotate( invqB, tangent );

	joint.lowerLimit = lowerLimit;
	joint.upperLimit = upperLimit;

	joint.accumulatedLinearImpulse = {};
	joint.accumulatedAngularImpulse = {};
	joint.accumulatedLimitImpulse = 0.0f;

	return constraint;
}

void impl::drawSlider( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

}