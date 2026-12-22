#pragma once

#include "../structs.h"

namespace impl {
	void solveRagdollConstraint( pod::Constraint& constraint, float dt );
	void solveRagdollPosition( pod::Constraint& constraint );
	void drawRagdoll( const pod::Constraint& constraint );
}

namespace limen {
	namespace physics {
		// B is held to A at `joint` (world) and turns from its rest pose by `lower` to `upper` (radians) as rotation vector components
		// equal means locked, rest pose is the current one unless given (B in A's frame)
		pod::Constraint& LIMEN_API constrainRagdoll( pod::Constraint& constraint, const pod::Vector3f& joint, const pod::Vector3f& lower, const pod::Vector3f& upper, const pod::Quaternion<>* rest = NULL );
	}
}