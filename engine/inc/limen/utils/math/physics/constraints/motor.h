#pragma once

#include "../structs.h"

namespace impl {
	void solve1DLinearMotor(
		pod::PhysicsBody& a, pod::PhysicsBody& b,
		const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& axis,
		float targetVelocity, float maxForce, float& accumulatedImpulse, float dt
	);
	void solve1DAngularMotor(
		pod::PhysicsBody& a, pod::PhysicsBody& b,
		const pod::Vector3f& axis,
		float targetVelocity, float maxTorque,
		float& accumulatedImpulse, float dt
	);
	void solveSpinConstraint( pod::Constraint& constraint, float dt );
}

namespace limen {
	namespace physics {
		pod::Constraint& LIMEN_API constrainMotor( pod::Constraint& constraint, float targetVelocity, float maxForceOrTorque );
		// B turned about `axis` (world, as it is now) at a speed, rad/s, by up to a torque, N m: a constraint of its motor alone
		pod::Constraint& LIMEN_API constrainSpin( pod::Constraint& constraint, const pod::Vector3f& axis, float targetVelocity, float maxTorque );
	}
}