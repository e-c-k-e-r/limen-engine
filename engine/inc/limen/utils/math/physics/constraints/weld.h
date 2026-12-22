#pragma once

#include "../structs.h"

namespace impl {
	void solveWeldConstraint( pod::Constraint& constraint, float dt );
	void drawWeld( const pod::Constraint& constraint );
}

namespace limen {
	namespace physics {
		pod::Constraint& LIMEN_API constrainWeld( pod::Constraint& constraint, const pod::Vector3f& joint, const pod::Vector3f& axis );
	}
}