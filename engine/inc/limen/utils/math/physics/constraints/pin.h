#pragma once

#include "../structs.h"

namespace impl {
	void solvePinConstraint( pod::Constraint& constraint, float dt );
}

namespace limen {
	namespace physics {
		// softly holds a body point at a world point, as a spring (`frequency`, `damping`, `mass` 0 = own)
		pod::Constraint& LIMEN_API pin( pod::PhysicsBody& body, const pod::Vector3f& point, float frequency = 6.0f, float damping = 1.0f, float mass = 0.0f, float maxForce = FLT_MAX );
		void LIMEN_API pinTarget( pod::Constraint& constraint, const pod::Vector3f& target );
		pod::Constraint* LIMEN_API findPin( pod::PhysicsBody& body ); // the body's pin, if it has one
		void LIMEN_API unpin( pod::PhysicsBody& body );
	}
}
