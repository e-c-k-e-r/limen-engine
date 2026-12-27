#include <limen/engine/object/object.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/math/physics/constraints.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/engine/ext.h>

namespace {
	// where a body's velocity first goes non-finite (`engine.physics.watch`), logged for the first few
	bool solved( const pod::PhysicsBody& body ) { return limen::vector::isValid( body.velocity ) && limen::vector::isValid( body.angularVelocity ); }
	bool watching() { static const bool on = limen::settings::get( "engine.physics.watch" ).as<bool>( true ); return on; } // (once: as the first step is taken)
	void say( const char* what, uint32_t iteration, const pod::PhysicsBody& a, const pod::PhysicsBody& b, const limen::stl::string& detail ) {
		static std::atomic<uint32_t> logged{ 0 };
		if ( logged.fetch_add( 1 ) >= 6 ) return;
		auto name = []( const pod::PhysicsBody& body ) { return body.object ? body.object->name() : limen::stl::string( "?" ); };
		LIMEN_MSG_WARNING( "Physics: the velocity of `{}` or `{}` is not a number after a {} in iteration {} of the solve: `{}` at {:.3f} {:.3f} {:.3f}, velocity {:.3f} {:.3f} {:.3f}, angular velocity {:.3f} {:.3f} {:.3f}, inverse mass {}; `{}` at {:.3f} {:.3f} {:.3f}, velocity {:.3f} {:.3f} {:.3f}, angular velocity {:.3f} {:.3f} {:.3f}, inverse mass {}; {}", name( a ), name( b ), what, iteration,
			name( a ), a.sim.position.x, a.sim.position.y, a.sim.position.z, a.velocity.x, a.velocity.y, a.velocity.z, a.angularVelocity.x, a.angularVelocity.y, a.angularVelocity.z, a.inverseMass,
			name( b ), b.sim.position.x, b.sim.position.y, b.sim.position.z, b.velocity.x, b.velocity.y, b.velocity.z, b.angularVelocity.x, b.angularVelocity.y, b.angularVelocity.z, b.inverseMass, detail );
	}
}

void impl::prepareConstraints( limen::stl::vector<pod::Constraint*>& constraints ) {
	// accumulated impulses are step-local, reset them before solving
	// (limit/motor impulses are clamped against the accumulated value, so a stale value saturates them after the first step)
	for ( auto* constraint : constraints ) {
		switch ( constraint->type ) {
			case pod::ConstraintType::BALL_AND_SOCKET: {
				constraint->ballSocket.accumulatedImpulse = {};
			} break;
			case pod::ConstraintType::HINGE: {
				constraint->hinge.accumulatedImpulse = {};
				constraint->hinge.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::CONE_TWIST: {
				constraint->coneTwist.accumulatedImpulse = {};
				constraint->coneTwist.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::RAGDOLL: {
				constraint->ragdoll.accumulatedImpulse = {};
				constraint->ragdoll.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::SLIDER: {
				constraint->slider.accumulatedLinearImpulse = {};
				constraint->slider.accumulatedAngularImpulse = {};
				constraint->slider.accumulatedLimitImpulse = 0.0f;
			} break;
			case pod::ConstraintType::DISTANCE: {
				constraint->distance.accumulatedImpulse = 0.0f;
			} break;
			case pod::ConstraintType::WELD: {
				constraint->weld.accumulatedLinearImpulse = {};
				constraint->weld.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::SPRING: {
				constraint->spring.accumulatedImpulse = 0.0f;
			} break;
			case pod::ConstraintType::PIN: {
				constraint->pin.accumulatedImpulse = {};
			} break;
			default: break;
		}
		constraint->motor.accumulatedMotorImpulse = 0.0f;
	}
}
void impl::solveConstraints( limen::stl::vector<pod::Constraint*>& constraints, float dt ) {
	impl::prepareConstraints( constraints );
	for ( uint32_t i = 0; i < limen::physics::settings.solverIterations; ++i ) {
		for ( auto* constraint : constraints ) impl::solveConstraint( *constraint, dt );
	}
}
// an island's contacts and constraints are solved together, each iteration does joints then contacts so each sees the other
// before it was all contacts then all joints, which left the joints the last word on velocity
void impl::solveIsland( limen::stl::vector<pod::Manifold>& manifolds, limen::stl::vector<pod::Constraint*>& constraints, float dt ) {
	// what holds still while the velocities are solved: each dynamic body's world inverse inertia and centre, computed once here
	auto hold = []( pod::PhysicsBody& body, bool on ) {
		if ( body.inverseMass == 0.0f || body.solving.valid == on ) return;
		body.solving.valid = false;
		if ( !on ) return;
		body.solving.position = impl::getPosition( body, true );
		body.solving.inverseInertia = impl::computeWorldInverseInertia( body );
		body.solving.valid = true;
	};
	auto holdAll = [&]( bool on ) {
		for ( auto& manifold : manifolds ) { hold( *manifold.a, on ); hold( *manifold.b, on ); }
		for ( auto* constraint : constraints ) { hold( *constraint->a, on ); hold( *constraint->b, on ); }
	};
	holdAll( true );
	impl::prepareManifolds( manifolds, dt );
	impl::prepareConstraints( constraints );
	const bool watch = watching();
	if ( watch ) {
		for ( auto* constraint : constraints ) if ( !solved( *constraint->a ) || !solved( *constraint->b ) ) say( "warm start of a joint", 0, *constraint->a, *constraint->b, FMT_FORMAT( "joint type {}", int( constraint->type ) ) );
		for ( auto& manifold : manifolds ) if ( !solved( *manifold.a ) || !solved( *manifold.b ) ) say( "warm start of a contact", 0, *manifold.a, *manifold.b, FMT_FORMAT( "contact of {} points, accumulated normal impulse of the first {}", manifold.points.size(), manifold.points.empty() ? 0.0f : manifold.points[0].accumulatedNormalImpulse ) );
	}
	for ( uint32_t i = 0; i < limen::physics::settings.solverIterations; ++i ) {
		for ( auto* constraint : constraints ) {
			const bool before = !watch || ( solved( *constraint->a ) && solved( *constraint->b ) );
			impl::solveConstraint( *constraint, dt );
			if ( watch && before && !( solved( *constraint->a ) && solved( *constraint->b ) ) ) say( "joint", i, *constraint->a, *constraint->b, FMT_FORMAT( "joint type {} (0 ball and socket, 1 hinge, 2 cone twist, 3 ragdoll, 4 slider, 5 distance, 6 weld, 7 spring, 8 pin), dt {}", int( constraint->type ), dt ) );
		}
		for ( auto& manifold : manifolds ) {
			const bool before = !watch || ( solved( *manifold.a ) && solved( *manifold.b ) );
			impl::resolveManifold( *manifold.a, *manifold.b, manifold, dt );
			if ( watch && before && !( solved( *manifold.a ) && solved( *manifold.b ) ) ) {
				limen::stl::string detail = FMT_FORMAT( "contact of {} points, colliders {} and {}", manifold.points.size(), int( manifold.a->collider.type ), int( manifold.b->collider.type ) );
				if ( !manifold.points.empty() ) { const auto& c = manifold.points[0]; detail += FMT_FORMAT( ", the first: point {:.3f} {:.3f} {:.3f}, normal {:.4f} {:.4f} {:.4f}, penetration {}, impulses {} {} {}", c.point.x, c.point.y, c.point.z, c.normal.x, c.normal.y, c.normal.z, c.penetration, c.accumulatedNormalImpulse, c.accumulatedTangentImpulse, c.accumulatedTangentImpulse2 ); }
				say( "contact", i, *manifold.a, *manifold.b, detail );
			}
		}
	}
	holdAll( false );
	// joint errors left over by their velocity solves, then the contacts
	if ( limen::physics::settings.ngsPositionSolver && limen::physics::settings.baumgarteCorrectionPercent > 0.0f ) {
		for ( uint32_t i = 0; i < 4; ++i ) for ( auto* constraint : constraints ) impl::solveConstraintPosition( *constraint );
	}
}
void impl::solveConstraintPosition( pod::Constraint& constraint ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET:
		case pod::ConstraintType::HINGE:
		case pod::ConstraintType::WELD: {
			return impl::solveBallSocketPosition( constraint );
		} break;
		case pod::ConstraintType::CONE_TWIST: {
			return impl::solveConeTwistPosition( constraint );
		} break;
		case pod::ConstraintType::RAGDOLL: {
			return impl::solveRagdollPosition( constraint );
		} break;
		default: break;
	}
}
void impl::solveConstraint( pod::Constraint& constraint, float dt ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET: {
			return impl::solveBallSocketConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::HINGE: {
			return impl::solveHingeConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::CONE_TWIST: {
			return impl::solveConeTwistConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::RAGDOLL: {
			return impl::solveRagdollConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::SLIDER: {
			return impl::solveSliderConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::DISTANCE: {
			return impl::solveDistanceConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::WELD: {
			return impl::solveWeldConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::SPRING: {
			return impl::solveSpringConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::PIN: {
			return impl::solvePinConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::MOTOR: {
			return impl::solveSpinConstraint( constraint, dt );
		} break;
	}
}

void limen::physics::setConstraintLimits( pod::Constraint& constraint, float lower, float upper ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::SLIDER:
			constraint.slider.lowerLimit = lower;
			constraint.slider.upperLimit = upper;
		break;
		case pod::ConstraintType::CONE_TWIST:
			constraint.coneTwist.swingLimit = lower;
			constraint.coneTwist.twistLimit = upper;
		break;
	}
}

pod::Constraint& limen::physics::constrain( pod::PhysicsBody& a, pod::PhysicsBody& b ) {
	auto& world = *a.world;
	// allocate constraint struct (pointer cringe because the vector WILL resize)
	auto* pointer = world.constraints.emplace_back(new pod::Constraint);
	auto& constraint = *pointer;
	constraint.a = &a;
	constraint.b = &b;
	++a.activity.constraints;
	++b.activity.constraints;
	return constraint;
}

void limen::physics::unconstrain( pod::PhysicsBody& body ) {
	if ( !body.world ) return;
	auto& world = *body.world;
	auto& constraints = world.constraints;
	// remove all constraints that reference this body
	for ( auto it = constraints.begin(); it != constraints.end(); ) {
		auto* constraint = *it;
		if ( constraint->a == &body || constraint->b == &body ) {
			if ( constraint->a->activity.constraints ) --constraint->a->activity.constraints;
			if ( constraint->b->activity.constraints ) --constraint->b->activity.constraints;
			if ( constraint->owner ) constraint->owner->wake(); // (it makes it again, or knows it is gone)
			it = constraints.erase(it);
			delete constraint;
		} else {
			++it;
		}
	}
}
void limen::physics::unconstrain( pod::Constraint& constraint ) {
	auto* world = constraint.a && constraint.a->world ? constraint.a->world : constraint.b ? constraint.b->world : NULL;
	if ( !world ) return;
	auto& constraints = world->constraints;
	auto it = std::find( constraints.begin(), constraints.end(), &constraint );
	if ( it == constraints.end() ) return;
	if ( constraint.a->activity.constraints ) --constraint.a->activity.constraints;
	if ( constraint.b->activity.constraints ) --constraint.b->activity.constraints;
	// what it held moves on its own again
	impl::wakeBody( *constraint.a );
	impl::wakeBody( *constraint.b );
	constraints.erase( it );
	delete &constraint;
}
pod::Constraint* limen::physics::constraintOf( const limen::physics::World& world, const limen::Object& owner ) {
	for ( auto* constraint : world.constraints ) if ( constraint->owner == &owner ) return constraint;
	return NULL;
}
void limen::physics::loadOf( const pod::Constraint& constraint, float dt, float& force, float& torque ) {
	using namespace limen::vector;
	float linear = 0.0f, angular = 0.0f;
	switch ( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET: linear = norm( constraint.ballSocket.accumulatedImpulse ); break;
		case pod::ConstraintType::HINGE: linear = norm( constraint.hinge.accumulatedImpulse ); angular = norm( constraint.hinge.accumulatedAngularImpulse ); break;
		case pod::ConstraintType::CONE_TWIST: linear = norm( constraint.coneTwist.accumulatedImpulse ); angular = norm( constraint.coneTwist.accumulatedAngularImpulse ); break;
		case pod::ConstraintType::RAGDOLL: linear = norm( constraint.ragdoll.accumulatedImpulse ); angular = norm( constraint.ragdoll.accumulatedAngularImpulse ); break;
		case pod::ConstraintType::SLIDER: linear = norm( constraint.slider.accumulatedLinearImpulse ) + std::fabs( constraint.slider.accumulatedLimitImpulse ); angular = norm( constraint.slider.accumulatedAngularImpulse ); break;
		case pod::ConstraintType::DISTANCE: linear = std::fabs( constraint.distance.accumulatedImpulse ); break;
		case pod::ConstraintType::WELD: linear = norm( constraint.weld.accumulatedLinearImpulse ); angular = norm( constraint.weld.accumulatedAngularImpulse ); break;
		case pod::ConstraintType::SPRING: linear = std::fabs( constraint.spring.accumulatedImpulse ); break;
		case pod::ConstraintType::PIN: linear = norm( constraint.pin.accumulatedImpulse ); break;
		case pod::ConstraintType::MOTOR: angular = std::fabs( constraint.motor.accumulatedMotorImpulse ); break;
		default: break;
	}
	force = dt > 0.0f ? linear / dt : 0.0f;
	torque = dt > 0.0f ? angular / dt : 0.0f;
}