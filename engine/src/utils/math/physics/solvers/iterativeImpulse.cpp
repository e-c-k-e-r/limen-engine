#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/solvers/iterativeImpulse.h>

void impl::iterativeImpulseSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt ) {
	const auto& rA = contact.rA;
	const auto& rB = contact.rB;
	const float invMassN = contact.inverseMassNormal;

	// normal impulse
	{
		auto vA = a.velocity + limen::vector::cross(a.angularVelocity, rA);
		auto vB = b.velocity + limen::vector::cross(b.angularVelocity, rB);
		auto rv = vB - vA;

		float velAlongNormal = limen::vector::dot(rv, contact.normal);

		float jN = (contact.restitutionVelocity - velAlongNormal) / invMassN;
		impl::applyImpulseTo(a, b, rA, rB, contact.normal, jN, contact.accumulatedNormalImpulse, 0 );
	}
	// pseudo impulse
	if ( !limen::physics::settings.ngsPositionSolver ) {
		float penetrationBias = std::max(contact.penetration - limen::physics::settings.baumgarteCorrectionSlop, 0.0f) * (limen::physics::settings.baumgarteCorrectionPercent / dt);
		penetrationBias = std::min(penetrationBias, limen::physics::settings.maxLinearCorrection / dt);

		auto pseudoVa = a.pseudoVelocity + limen::vector::cross(a.pseudoAngularVelocity, rA);
		auto pseudoVb = b.pseudoVelocity + limen::vector::cross(b.pseudoAngularVelocity, rB);
		float pseudoVelAlongNormal = limen::vector::dot(pseudoVb - pseudoVa, contact.normal);

		float jP = (penetrationBias - pseudoVelAlongNormal) / invMassN;
		impl::applyPseudoImpulseTo(a, b, rA, rB, contact.normal, jP, contact.accumulatedPseudoImpulse, 0 );
	}
	// tangent friction
	impl::solveFriction( a, b, rA, rB, contact );
}

// separating velocity is decided once from the arrival velocity: read each pass, the first bounced the pair and the second took the bounce back out
void impl::prepareRestitution( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt ) {
	contact.restitutionVelocity = 0.0f;
	contact.approach = 0.0f;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return;

	auto rA = contact.point - impl::getPosition( a, true );
	auto rB = contact.point - impl::getPosition( b, true );
	auto vA = a.velocity + limen::vector::cross( a.angularVelocity, rA );
	auto vB = b.velocity + limen::vector::cross( b.angularVelocity, rB );
	float velAlongNormal = limen::vector::dot( vB - vA, contact.normal );
	if ( velAlongNormal < 0.0f ) contact.approach = -velAlongNormal;

	float e = impl::combineMaterial( a.material.restitutionCombine, b.material.restitutionCombine, a.material.restitution, b.material.restitution );
	if ( e <= 0.0f ) return;

	// gravity and settling are not impacts, nothing bounces under the threshold
	auto gA = limen::physics::getGravity( a );
	auto gB = limen::physics::getGravity( b );
	float vSlop = std::sqrt( std::max( limen::vector::magnitude( gA ), limen::vector::magnitude( gB ) ) ) * dt;
	if ( velAlongNormal < -std::max( vSlop, limen::physics::settings.restitutionThreshold ) ) contact.restitutionVelocity = -e * velAlongNormal;
}

void impl::prepareFriction( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Contact& contact ) {
	const auto& n = contact.normal;

	// friction is two impulses accumulated along two fixed directions kept in a cone together, so the directions can't change between iterations or steps
	// they used to be rebuilt from the instantaneous sliding direction each iteration
	auto t1 = contact.tangent - n * limen::vector::dot( n, contact.tangent );
	float t1Length2 = limen::vector::magnitude( t1 );
	if ( t1Length2 < 0.25f ) {
		// new contact or one whose normal turned: start along the slide so the important constraint is solved best
		auto rA = contact.point - impl::getPosition( a, true );
		auto rB = contact.point - impl::getPosition( b, true );
		auto vA = a.velocity + limen::vector::cross( a.angularVelocity, rA );
		auto vB = b.velocity + limen::vector::cross( b.angularVelocity, rB );
		auto rv = vB - vA;
		t1 = rv - n * limen::vector::dot( rv, n );
		t1Length2 = limen::vector::magnitude( t1 );
		t1 = t1Length2 > EPS2 ? t1 / std::sqrt( t1Length2 ) : impl::computeTangent( n );
		contact.tangent2 = {};
		contact.accumulatedTangentImpulse = 0.0f;
		contact.accumulatedTangentImpulse2 = 0.0f;
		contact.accumulatedRollingImpulse = 0.0f;
		contact.accumulatedRollingImpulse2 = 0.0f;
		contact.accumulatedSpinImpulse = 0.0f;
	} else {
		t1 = t1 / std::sqrt( t1Length2 );
	}
	// second direction follows the old one, a flipped normal must not flip it
	auto t2 = contact.tangent2 - n * limen::vector::dot( n, contact.tangent2 ) - t1 * limen::vector::dot( t1, contact.tangent2 );
	float t2Length2 = limen::vector::magnitude( t2 );
	if ( t2Length2 < 0.25f ) {
		t2 = limen::vector::cross( n, t1 );
		contact.accumulatedTangentImpulse2 = 0.0f;
		contact.accumulatedRollingImpulse2 = 0.0f;
	} else {
		t2 = t2 / std::sqrt( t2Length2 );
	}
	contact.tangent = t1;
	contact.tangent2 = t2;

	// what the iterations would otherwise make again each time
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );
	contact.rA = contact.point - impl::getPosition( a, true );
	contact.rB = contact.point - impl::getPosition( b, true );
	contact.inverseMassNormal = impl::computeEffectiveMass( ctxA, ctxB, pod::JacobianRow{ contact.rA, contact.rB, n } );
	contact.inverseMassTangent = impl::computeEffectiveMass( ctxA, ctxB, pod::JacobianRow{ contact.rA, contact.rB, t1 } );
	contact.inverseMassTangent2 = impl::computeEffectiveMass( ctxA, ctxB, pod::JacobianRow{ contact.rA, contact.rB, t2 } );
	contact.staticFriction = impl::combineMaterial( a.material.frictionCombine, b.material.frictionCombine, a.material.staticFriction, b.material.staticFriction );
	contact.dynamicFriction = std::min( contact.staticFriction, impl::combineMaterial( a.material.frictionCombine, b.material.frictionCombine, a.material.dynamicFriction, b.material.dynamicFriction ) );
}

void impl::solveFriction( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, pod::Contact& contact ) {
	auto vA = a.velocity + limen::vector::cross( a.angularVelocity, rA );
	auto vB = b.velocity + limen::vector::cross( b.angularVelocity, rB );
	auto rv = vB - vA;

	const float invMass1 = contact.inverseMassTangent;
	const float invMass2 = contact.inverseMassTangent2;
	if ( invMass1 <= 0.0f || invMass2 <= 0.0f ) return; // nothing here can move

	// what the accumulated friction would have to be to stop the slip along each direction...
	float next1 = contact.accumulatedTangentImpulse - limen::vector::dot( rv, contact.tangent ) / invMass1;
	float next2 = contact.accumulatedTangentImpulse2 - limen::vector::dot( rv, contact.tangent2 ) / invMass2;

	// kept inside Coulomb's cone: up to mu_s * N holds, past it slips with mu_d * N
	// coefficients combined by the bodies' material modes, average by default
	const float mu_s = contact.staticFriction;
	const float mu_d = contact.dynamicFriction;
	float normalImpulse = contact.accumulatedNormalImpulse;
	float length = std::sqrt( next1 * next1 + next2 * next2 );
	if ( length > mu_s * normalImpulse ) {
		float scale = length > 0.0f ? mu_d * normalImpulse / length : 0.0f;
		next1 *= scale;
		next2 *= scale;
	}

	float delta1 = next1 - contact.accumulatedTangentImpulse;
	float delta2 = next2 - contact.accumulatedTangentImpulse2;
	contact.accumulatedTangentImpulse = next1;
	contact.accumulatedTangentImpulse2 = next2;
	impl::applyImpulseTo( a, b, rA, rB, contact.tangent * delta1 + contact.tangent2 * delta2 );

	float mu_r = std::max( a.material.rollingFriction, b.material.rollingFriction );
	if ( mu_r > 0.0f || contact.accumulatedRollingImpulse != 0.0f || contact.accumulatedRollingImpulse2 != 0.0f ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );
		const pod::Vector3f* axes[2] = { &contact.tangent, &contact.tangent2 };
		float* accumulated[2] = { &contact.accumulatedRollingImpulse, &contact.accumulatedRollingImpulse2 };
		float limit = mu_r * normalImpulse;
		for ( int i = 0; i < 2; ++i ) {
			const auto& axis = *axes[i];
			float invMass = impl::computeAngularMassMatrixLine( ctxA, ctxB, axis, axis );
			if ( invMass <= EPS ) { *accumulated[i] = 0.0f; continue; } // nothing here can roll
			float relative = limen::vector::dot( b.angularVelocity - a.angularVelocity, axis );
			float next = std::clamp( *accumulated[i] - relative / invMass, -limit, limit );
			float delta = next - *accumulated[i];
			*accumulated[i] = next;
			impl::applyAngularImpulseTo( a, b, axis * delta );
		}
	}

	// spinning friction (Bullet's, PhysX's torsional): the same for angular velocity about the normal, which a ball spinning on the spot needs
	// limited to mu_spin times the normal impulse, zero by default so a body keeps turning on a smooth floor
	float mu_spin = std::max( a.material.spinningFriction, b.material.spinningFriction );
	if ( mu_spin > 0.0f || contact.accumulatedSpinImpulse != 0.0f ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );
		float invMass = impl::computeAngularMassMatrixLine( ctxA, ctxB, contact.normal, contact.normal );
		if ( invMass <= EPS ) {
			contact.accumulatedSpinImpulse = 0.0f; // nothing here can spin
		} else {
			float limit = mu_spin * normalImpulse;
			float relative = limen::vector::dot( b.angularVelocity - a.angularVelocity, contact.normal );
			float next = std::clamp( contact.accumulatedSpinImpulse - relative / invMass, -limit, limit );
			float delta = next - contact.accumulatedSpinImpulse;
			contact.accumulatedSpinImpulse = next;
			impl::applyAngularImpulseTo( a, b, contact.normal * delta );
		}
	}
}

void impl::applyAngularImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& angularImpulse ) {
	if ( a.inverseMass != 0.0f ) a.angularVelocity -= limen::matrix::multiply( impl::computeWorldInverseInertia( a ), angularImpulse );
	if ( b.inverseMass != 0.0f ) b.angularVelocity += limen::matrix::multiply( impl::computeWorldInverseInertia( b ), angularImpulse );
}
