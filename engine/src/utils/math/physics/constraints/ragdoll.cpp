#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/constraints.h>

namespace {
	// where B's turn from rest is against the limits: world axis per component and how far past (0 inside)
	struct Turn {
		pod::Vector3f axes[3];
		float error[3] = {};
		bool active[3] = {};
		bool locked[3] = {};
	};
	Turn measure( const pod::Constraint& constraint ) {
		auto& joint = constraint.ragdoll;
		auto tA = impl::getTransform( *constraint.a );
		auto tB = impl::getTransform( *constraint.b );

		// B in A's frame, and that from where it rests: a turn about B's own axes
		auto relative = limen::quaternion::multiply( limen::quaternion::inverse( tA.orientation ), tB.orientation );
		auto turn = limen::quaternion::multiply( limen::quaternion::inverse( joint.restRelative ), relative );
		if ( turn.w < 0.0f ) turn = turn * -1.0f; // the short way round

		// rotation vector, for a turn about one axis it is that angle in that component
		pod::Vector3f v = { turn.x, turn.y, turn.z };
		float s = std::sqrt( limen::vector::dot( v, v ) );
		pod::Vector3f vector = s > 1.0e-6f ? v * ( 2.0f * std::atan2( s, turn.w ) / s ) : v * 2.0f;

		Turn result;
		const pod::Vector3f basis[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		for ( auto k = 0; k < 3; ++k ) {
			result.axes[k] = limen::quaternion::rotate( tB.orientation, basis[k] );
			result.locked[k] = joint.upper[k] - joint.lower[k] < 1.0e-4f;
			float error = 0.0f;
			if ( vector[k] > joint.upper[k] ) error = vector[k] - joint.upper[k];
			else if ( vector[k] < joint.lower[k] ) error = vector[k] - joint.lower[k];
			result.error[k] = std::clamp( error, -limen::physics::settings.maxAngularCorrection, limen::physics::settings.maxAngularCorrection );
			result.active[k] = result.locked[k] || error != 0.0f;
		}
		return result;
	}
}

void impl::solveRagdollConstraint( pod::Constraint& constraint, float dt ) {
	auto& joint = constraint.ragdoll;
	auto& a = *constraint.a;
	auto& b = *constraint.b;

	// solve linearly
	impl::solveBallSocketConstraint( constraint, dt );

	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );
	auto turn = measure( constraint );
	// with the position solver an exceeded limit is fixed there, velocity only stops it going further
	float correction = limen::physics::settings.ngsPositionSolver ? 0.0f : limen::physics::settings.baumgarteCorrectionPercent / dt;

	for ( auto k = 0; k < 3; ++k ) {
		if ( !turn.active[k] ) { joint.accumulatedAngularImpulse[k] = 0.0f; continue; }
		auto& axis = turn.axes[k];
		float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, axis, axis );
		if ( invMassN <= EPS ) continue;

		float relative = limen::vector::dot( b.angularVelocity - a.angularVelocity, axis );
		float j = -( relative + correction * turn.error[k] ) / invMassN;
		// past the upper limit only push back, past the lower the other way; a locked axis holds either way
		float lowest = -FLT_MAX, highest = FLT_MAX;
		if ( !turn.locked[k] ) ( turn.error[k] > 0.0f ? highest : lowest ) = 0.0f;
		auto impulse = axis * impl::accumulateImpulseTo( j, joint.accumulatedAngularImpulse[k], lowest, highest );
		if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( ctxA.invI, impulse );
		if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( ctxB.invI, impulse );
	}
}

void impl::solveRagdollPosition( pod::Constraint& constraint ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return;

	impl::solveBallSocketPosition( constraint );

	auto turn = measure( constraint );
	for ( auto k = 0; k < 3; ++k ) {
		if ( turn.error[k] == 0.0f ) continue;
		auto& axis = turn.axes[k];
		float invMassN = impl::computeAngularMassMatrixLine( impl::solverBodyContext( a ), impl::solverBodyContext( b ), axis, axis );
		if ( invMassN <= EPS ) continue;
		impl::applyAngularPositionImpulseTo( a, b, axis * ( -turn.error[k] * limen::physics::settings.baumgarteCorrectionPercent / invMassN ) );
	}
}

pod::Constraint& limen::physics::constrainRagdoll( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& lower, const pod::Vector3f& upper, const pod::Quaternion<>* rest ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto& joint = constraint.ragdoll;
	constraint.type = pod::ConstraintType::RAGDOLL;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );

	joint.accumulatedImpulse = {};
	joint.accumulatedAngularImpulse = {};

	joint.restRelative = rest ? *rest : limen::quaternion::multiply( limen::quaternion::inverse( tA.orientation ), tB.orientation );
	joint.lower = lower;
	joint.upper = upper;

	return constraint;
}

void impl::drawRagdoll( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

	const auto& joint = constraint.ragdoll;
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto pA = impl::apply( tA, joint.localAnchorA );
	auto pB = impl::apply( tB, joint.localAnchorB );
	limen::debug::drawLine( pA, pB, pod::Vector4f{ 1, 1, 0, 1 } ); // yellow

	// B's three axes, which the limits are about
	const pod::Vector4f colors[3] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
	const pod::Vector3f basis[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	for ( auto k = 0; k < 3; ++k ) limen::debug::drawLine( pB, pB + limen::quaternion::rotate( tB.orientation, basis[k] ) * 0.2f, colors[k] );
}