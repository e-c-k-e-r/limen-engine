#pragma once

#include "../structs.h"

namespace impl {
	void solveBallSocketConstraint( pod::Constraint& constraint, float dt );
	void solveBallSocketPosition( pod::Constraint& constraint );
	void drawBallSocket( const pod::Constraint& constraint );
}

namespace limen {
	namespace physics {
		pod::Constraint& LIMEN_API constrainBallSocket( pod::Constraint& constraint, const pod::Vector3f& joint );
	}
}