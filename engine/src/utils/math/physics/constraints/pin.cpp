#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

void impl::solvePinConstraint( pod::Constraint& constraint, float dt ) {
	auto& pin = constraint.pin;
	auto& body = *constraint.b;
	if ( body.inverseMass == 0.0f || dt <= EPS ) return;

	auto ctx = impl::solverBodyContext( body );
	pod::SolverBodyContext world = {};
	auto transform = impl::getTransform( body );
	auto r = limen::quaternion::rotate( transform.orientation, pin.localAnchor * transform.scale );

	const float mass = pin.mass > 0.0f ? pin.mass : 1.0f / ctx.invM;
	const float omega = 2.0f * (float) M_PI * pin.frequency;
	const float damping = 2.0f * mass * pin.damping * omega;
	const float stiffness = mass * omega * omega;
	float gamma = dt * ( damping + dt * stiffness );
	gamma = gamma > EPS ? 1.0f / gamma : 0.0f;
	const float beta = dt * stiffness * gamma;

	pod::Matrix3f K = {};
	pod::Vector3f axes[3] = { {1,0,0}, {0,1,0}, {0,0,1} };
	for ( auto i = 0; i < 3; ++i ) {
		auto rowI = pod::JacobianRow{ pod::Vector3f{}, r, axes[i] };
		for ( auto j = 0; j < 3; ++j ) {
			auto rowJ = pod::JacobianRow{ pod::Vector3f{}, r, axes[j] };
			K(i, j) = impl::computeMassMatrixLine( world, ctx, rowI, rowJ );
		}
		K(i,i) += gamma;
	}

	const pod::Vector3f error = ( transform.position + r ) - pin.target;
	const pod::Vector3f velocity = body.velocity + limen::vector::cross( body.angularVelocity, r );
	pod::Vector3f impulse = limen::matrix::multiply( limen::matrix::inverse( K ), -( velocity + error * beta + pin.accumulatedImpulse * gamma ) );

	pod::Vector3f accumulated = pin.accumulatedImpulse + impulse;
	const float most = pin.maxForce * dt;
	const float size2 = limen::vector::dot( accumulated, accumulated );
	if ( size2 > most * most && size2 > EPS ) accumulated = accumulated * ( most / std::sqrt( size2 ) );
	impulse = accumulated - pin.accumulatedImpulse;
	pin.accumulatedImpulse = accumulated;

	body.velocity += impulse * ctx.invM;
	body.angularVelocity += limen::matrix::multiply( impl::computeWorldInverseInertia( body ), limen::vector::cross( r, impulse ) );
}

pod::Constraint& limen::physics::pin( pod::PhysicsBody& body, const pod::Vector3f& point, float frequency, float damping, float mass, float maxForce ) {
	auto& constraint = limen::physics::constrain( body, body );
	constraint.type = pod::ConstraintType::PIN;
	auto& joint = constraint.pin;
	joint.localAnchor = impl::applyInverse( impl::getTransform( body ), point );
	joint.target = point;
	joint.accumulatedImpulse = {};
	joint.frequency = frequency;
	joint.damping = damping;
	joint.maxForce = maxForce;
	joint.mass = mass;
	return constraint;
}

void limen::physics::pinTarget( pod::Constraint& constraint, const pod::Vector3f& target ) {
	if ( constraint.type != pod::ConstraintType::PIN ) return;
	if ( constraint.pin.target != target && constraint.b ) impl::wakeBody( *constraint.b );
	constraint.pin.target = target;
}

pod::Constraint* limen::physics::findPin( pod::PhysicsBody& body ) {
	if ( !body.world ) return NULL;
	for ( auto* constraint : body.world->constraints ) if ( constraint->type == pod::ConstraintType::PIN && constraint->b == &body ) return constraint;
	return NULL;
}

void limen::physics::unpin( pod::PhysicsBody& body ) {
	if ( !body.world ) return;
	auto& constraints = body.world->constraints;
	for ( auto it = constraints.begin(); it != constraints.end(); ) {
		auto* constraint = *it;
		if ( constraint->type == pod::ConstraintType::PIN && constraint->b == &body ) {
			if ( body.activity.constraints ) --body.activity.constraints;
			if ( body.activity.constraints ) --body.activity.constraints;
			it = constraints.erase( it );
			delete constraint;
		} else ++it;
	}
	impl::wakeBody( body );
}
