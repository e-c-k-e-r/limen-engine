#pragma once

#include "structs.h"
#include <limen/utils/debug/draw.h>

namespace impl {
	void drawManifold( const pod::Manifold& manifold );
	void drawBody( const pod::PhysicsBody& body );
	void drawConstraint( const pod::Constraint& constraint, bool always = false ); // always: whatever the debug draw settings say (an editor's selection)
	void draw( const limen::physics::World& world, float dt = 0 );
}