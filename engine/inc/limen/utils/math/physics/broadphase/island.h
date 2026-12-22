#pragma once

#include "../structs.h"

namespace impl {
	void buildIslands( const pod::BVH::pairs_t& pairs, const limen::stl::vector<pod::PhysicsBody*>& bodies, const limen::stl::vector<pod::Constraint*>& constraints, limen::stl::vector<pod::Island>& islands );
}