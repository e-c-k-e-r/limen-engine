#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/solvers.h>
#include <limen/utils/math/physics/constraints/contact.h>

namespace {
	// one position correction pass: `percent` of what is beyond the slop up to `limit`, `heldOnly` for static contacts
	void correct( limen::stl::vector<pod::Manifold>& manifolds, float percent, float limit, bool heldOnly ) {
		for ( auto& manifold : manifolds ) {
			const impl::Steadied steadied( manifold );
			auto& a = *manifold.a;
			auto& b = *manifold.b;

			if ( (a.collider.category & pod::Collider::CATEGORY_TRIGGER) || (b.collider.category & pod::Collider::CATEGORY_TRIGGER) ) continue;
			
			auto tA = impl::getTransform( a );
			auto tB = impl::getTransform( b );

			auto& aT = *a.transform;
			auto& bT = *b.transform;

			if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) continue;
			if ( heldOnly && a.inverseMass != 0.0f && b.inverseMass != 0.0f ) continue;

			for ( auto& c : manifold.points ) {
				auto rA = limen::quaternion::rotate( tA.orientation, c.localA * tA.scale );
				auto rB = limen::quaternion::rotate( tB.orientation, c.localB * tB.scale );

				auto pA = tA.position + rA;
				auto pB = tB.position + rB;
				
				auto row = pod::JacobianRow{ rA, rB, c.normal };

				float penetration = limen::vector::dot( pA - pB, c.normal );

				float C = std::clamp( penetration - limen::physics::settings.baumgarteCorrectionSlop, 0.0f, limit );
				if ( C <= 0.0f ) continue;

				// (only for a contact to correct: the world inverse inertias are most of a pass)
				auto ctxA = impl::solverBodyContext( a );
				auto ctxB = impl::solverBodyContext( b );
				float invMassN = impl::computeEffectiveMass( ctxA, ctxB, row );
				float lambda = (C / invMassN) * percent;
				pod::Vector3f P = c.normal * lambda;

				// apply impulses directly
				if ( ctxA.invM > 0.0f ) {
					pod::Vector3f translation = P * ctxA.invM;
					aT.position -= translation;
					tA.position -= translation;

					pod::Vector3f deltaAngleA = limen::matrix::multiply(ctxA.invI, limen::vector::cross(rA, -P));
					float angleA2 = limen::vector::magnitude( deltaAngleA );
					if ( angleA2 > EPS2 ) {
						float angleA = std::sqrt( angleA2 );
						pod::Quaternion<> dq = limen::quaternion::axisAngle(deltaAngleA / angleA, angleA);
						impl::rotateAboutCenter( a, dq );
						tA.orientation = limen::quaternion::multiply(dq, tA.orientation);
					}	
				}

				if ( ctxB.invM > 0.0f ) {
					pod::Vector3f translation = P * ctxB.invM;
					bT.position += translation;
					tB.position += translation;

					pod::Vector3f deltaAngleB = limen::matrix::multiply(ctxB.invI, limen::vector::cross(rB, P));
					float angleB2 = limen::vector::magnitude( deltaAngleB );
					if ( angleB2 > EPS2 ) {
						float angleB = std::sqrt( angleB2 );
						pod::Quaternion<> dq = limen::quaternion::axisAngle(deltaAngleB / angleB, angleB);
						impl::rotateAboutCenter( b, dq );
						tB.orientation = limen::quaternion::multiply(dq, tB.orientation);
					}
				}
			}
		}
	}
}

void impl::solvePositions( limen::stl::vector<pod::Manifold>& manifolds, float dt, uint32_t iterations ) {
	if ( !limen::physics::settings.ngsPositionSolver ) return;
	if ( limen::physics::settings.baumgarteCorrectionPercent <= 0 ) return;
	for ( uint32_t i = 0; i < iterations; ++i ) ::correct( manifolds, limen::physics::settings.baumgarteCorrectionPercent, limen::physics::settings.maxLinearCorrection, false );
	// what doesn't move has the last word in full: corrections between moving bodies are of the depth one is in the other
	// a prop pressed down had the floor correct it by the little the floor was pushed in, so it sank
	::correct( manifolds, 1.0f, 0.5f, true );
}