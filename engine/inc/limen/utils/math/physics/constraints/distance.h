#pragma once

#include "../structs.h"

namespace impl {
	void solveDistanceConstraint( pod::Constraint& constraint, float dt );
	void drawDistance( const pod::Constraint& contact );
}

namespace limen {
	namespace physics {
		pod::Constraint& LIMEN_API constrainDistance( pod::Constraint& constraint, const pod::Vector3f& pA, const pod::Vector3f& pB, bool isRope = false );
	}
}
