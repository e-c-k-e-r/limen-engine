#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solve1DLinearMotor(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& axis,
	float targetVelocity, float maxForce, float& accumulatedImpulse, float dt
) {
	auto vA = (a.velocity + limen::vector::cross(a.angularVelocity, rA));
	auto vB = (b.velocity + limen::vector::cross(b.angularVelocity, rB));
	auto relVel = vB - vA;
	float currentSpeed = limen::vector::dot(relVel, axis);
	float invMassN = impl::computeEffectiveMass( a, b, rA, rB, axis );

	if ( invMassN <= EPS ) return;

	float j = (targetVelocity - currentSpeed) / invMassN;
	float maxImpulse = maxForce * dt;
	impl::applyImpulseTo(a, b, rA, rB, axis, j, accumulatedImpulse, -maxImpulse, maxImpulse);
}

void impl::solve1DAngularMotor(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& axis,
	float targetVelocity, float maxTorque,
	float& accumulatedImpulse, float dt
) {
	auto relAngularVel = b.angularVelocity - a.angularVelocity;
	float currentSpeed = limen::vector::dot(relAngularVel, axis);
	
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );
	float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, axis ,axis );
	if ( invMassN <= EPS ) return;

	float j = (targetVelocity - currentSpeed) / invMassN;
	float maxImpulse = maxTorque * dt;
	auto jDelta = impl::accumulateImpulseTo( j, accumulatedImpulse, -maxImpulse, maxImpulse  );

	pod::Vector3f impulse = axis * jDelta;
	if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulse );
	if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulse );
}

pod::Constraint& limen::physics::constrainMotor( pod::Constraint& constraint, float targetVelocity, float maxForceOrTorque ) {
	auto& motor = constraint.motor;

	motor.enabled = true;
	motor.targetVelocity = targetVelocity;
	motor.maxMotorTorque = maxForceOrTorque;
	motor.accumulatedMotorImpulse = 0.0f;

	return constraint;
}
pod::Constraint& limen::physics::constrainSpin( pod::Constraint& constraint, const pod::Vector3f& axis, float targetVelocity, float maxTorque ) {
	const auto tB = impl::getTransform( *constraint.b );
	constraint.type = pod::ConstraintType::MOTOR;
	constraint.hinge.localAxisB = limen::quaternion::rotate( limen::quaternion::inverse( tB.orientation ), limen::vector::normalize( axis ) );
	constraint.hinge.accumulatedImpulse = {};
	constraint.hinge.accumulatedAngularImpulse = {};
	return limen::physics::constrainMotor( constraint, targetVelocity, maxTorque );
}
void impl::solveSpinConstraint( pod::Constraint& constraint, float dt ) {
	auto& motor = constraint.motor;
	if ( !motor.enabled ) return;
	const auto axis = limen::quaternion::rotate( impl::getTransform( *constraint.b ).orientation, constraint.hinge.localAxisB );
	impl::solve1DAngularMotor( *constraint.a, *constraint.b, axis, motor.targetVelocity, motor.maxMotorTorque, motor.accumulatedMotorImpulse, dt );
}
