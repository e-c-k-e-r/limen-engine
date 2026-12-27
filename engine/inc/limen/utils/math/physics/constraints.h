#pragma once

#include "structs.h"

#include "constraints/contact.h"
#include "constraints/ballSocket.h"
#include "constraints/hinge.h"
#include "constraints/coneTwist.h"
#include "constraints/ragdoll.h"
#include "constraints/slider.h"
#include "constraints/distance.h"
#include "constraints/weld.h"
#include "constraints/spring.h"
#include "constraints/pin.h"
#include "constraints/motor.h"

namespace impl {
	void solveConstraint( pod::Constraint& constraint, float dt );
	void solveConstraintPosition( pod::Constraint& constraint );
	void prepareConstraints( limen::stl::vector<pod::Constraint*>& constraint );
	void solveConstraints( limen::stl::vector<pod::Constraint*>& constraint, float dt );
	void solveIsland( limen::stl::vector<pod::Manifold>& manifolds, limen::stl::vector<pod::Constraint*>& constraints, float dt );
}
	
namespace limen {
	namespace physics {
		pod::Constraint& LIMEN_API constrain( pod::PhysicsBody&, pod::PhysicsBody& );
		void LIMEN_API unconstrain( pod::PhysicsBody& );
		void LIMEN_API unconstrain( pod::Constraint& ); // that one, freed
		pod::Constraint* LIMEN_API constraintOf( const limen::physics::World&, const limen::Object& owner ); // the first it made that is in the world
		// what a step's solve took to hold it: its linear and angular impulses over the step, N and N m
		void LIMEN_API loadOf( const pod::Constraint&, float dt, float& force, float& torque );

		void LIMEN_API setConstraintLimits( pod::Constraint& constraint, float lower, float upper );
	}
}