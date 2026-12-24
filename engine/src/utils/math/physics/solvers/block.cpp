#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/solvers/block.h>
#include <limen/utils/math/physics/solvers/iterativeImpulse.h>

namespace impl {
	template<size_t N, typename T = float>
	bool blockNxNSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );

		auto pA = impl::getPosition( a, true );
		auto pB = impl::getPosition( b, true );

		pod::Matrix<T,N> K = {};
		for ( auto i = 0; i < N; i++ ) {
			auto& cI = manifold.points[i];
			auto rowI = pod::JacobianRow{ cI.point - pA, cI.point - pB, cI.normal };

			for ( auto j = 0; j < N; j++ ) {
				auto& cJ = manifold.points[j];
				auto rowJ = pod::JacobianRow{ cJ.point - pA, cJ.point - pB, cJ.normal };
				K(i,j) = impl::computeMassMatrixLine( ctxA, ctxB, rowI, rowJ );
			}

			K(i,i) += limen::physics::settings.contactCFM * ( 1.0f + ctxA.invM + ctxB.invM );
		}

		pod::Vector<T,N> rhs = {};
		pod::Vector<T,N> K_lambda = {};

		for ( auto i = 0; i < N; i++ ) {
			auto& contact = manifold.points[i];

			pod::Vector3f vA = a.velocity + limen::vector::cross( a.angularVelocity, contact.point - pA );
			pod::Vector3f vB = b.velocity + limen::vector::cross( b.angularVelocity, contact.point - pB );
			float vRel = limen::vector::dot((vB - vA), contact.normal);

			rhs[i] = -vRel + contact.restitutionVelocity;
			K_lambda[i] = contact.accumulatedNormalImpulse;
		}

		pod::Matrix<T,N> Kinv = limen::matrix::inverse( K );

		// change in impulse that takes relative normal velocities to their targets
		// they already include the accumulated impulse, K^-1 (rhs - K lambda) took it out twice
		pod::Vector<T,N> dLambda = limen::matrix::multiply( Kinv, rhs );

		{
			float residual = 0.0f, scale = 1.0f;
			bool finite = true;
			for ( auto i = 0; i < N; i++ ) {
				float row = 0.0f;
				for ( auto j = 0; j < N; j++ ) row += K(i,j) * dLambda[j];
				finite = finite && limen::math::isFinite( row ) && limen::math::isFinite( dLambda[i] );
				residual = std::max( residual, std::fabs( row - rhs[i] ) );
				scale = std::max( scale, std::fabs( rhs[i] ) );
			}
			if ( !finite || residual > 0.05f * scale ) return false;
		}

		// check if contacts are all valid
		int invalidContactIndex = -1;
		for ( auto i = 0; i < N; i++ ) {
			if ( K_lambda[i] + dLambda[i] < 0.0f ) {
				invalidContactIndex = i;
				break;
			}
		}
		// invalid contact found
		if ( invalidContactIndex != -1 ) {
			bool success = false;
			// reduce the manifold
			if ( limen::physics::settings.resolveBlockContact && N > 1 ) {
			#if 1
				pod::Manifold reducedManifold = manifold;
				reducedManifold.points.erase( reducedManifold.points.begin() + invalidContactIndex );
				// re-solve
				success = impl::blockSolver( a, b, reducedManifold, dt );
				// copy back to original manifold
				if ( success ) manifold = reducedManifold;
			#else
				pod::Manifold reducedManifold = manifold;
				reducedManifold.points.erase( reducedManifold.points.begin() + invalidContactIndex );
				manifold.points[invalidContactIndex].accumulatedNormalImpulse = 0.0f;
				manifold.points[invalidContactIndex].accumulatedTangentImpulse = 0.0f;

				// re-solve
				success = impl::blockSolver( a, b, reducedManifold, dt );
				// copy back to original manifold
				for ( size_t i = 0, r = 0; i < N; i++ ) {
					if ( i != invalidContactIndex ) {
						manifold.points[i] = reducedManifold.points[r++];
					}
				}
			#endif
			}
			return success;
		}

		for ( auto i = 0; i < N; i++ ) {
			auto& contact = manifold.points[i];
			pod::Vector3f rA = contact.point - pA;
			pod::Vector3f rB = contact.point - pB;

			// normal impulse
			{
				float jN = dLambda[i];
				impl::applyImpulseTo( a, b, rA, rB, contact.normal, jN, contact.accumulatedNormalImpulse );
			}
			// pseudo impulse
			if ( !limen::physics::settings.ngsPositionSolver ) {
				float penetrationBias = std::max(contact.penetration - limen::physics::settings.baumgarteCorrectionSlop, 0.0f) * (limen::physics::settings.baumgarteCorrectionPercent / dt);
				penetrationBias = std::min(penetrationBias, limen::physics::settings.maxLinearCorrection / dt);

				pod::Vector3f pseudoVa = a.pseudoVelocity + limen::vector::cross(a.pseudoAngularVelocity, rA);
				pod::Vector3f pseudoVb = b.pseudoVelocity + limen::vector::cross(b.pseudoAngularVelocity, rB);
				float pseudoVelAlongNormal = limen::vector::dot(pseudoVb - pseudoVa, contact.normal);

				float invMassN = impl::computeEffectiveMass(a, b, rA, rB, contact.normal);
				float jP = (penetrationBias - pseudoVelAlongNormal) / invMassN;
				impl::applyPseudoImpulseTo(a, b, rA, rB, contact.normal, jP, contact.accumulatedPseudoImpulse, 0 );
			}
			// tangent friction
			impl::solveFriction( a, b, rA, rB, contact );
		}

		return true;
	}
}

bool impl::block2x2Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<2>( a, b, manifold, dt );
}
bool impl::block3x3Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<3>( a, b, manifold, dt );
}
bool impl::block4x4Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<4>( a, b, manifold, dt );
}
bool impl::blockSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	if ( manifold.points.size() == 2 ) return impl::block2x2Solver( a, b, manifold, dt );
	if ( manifold.points.size() == 3 ) return impl::block3x3Solver( a, b, manifold, dt );
	if ( manifold.points.size() == 4 ) return impl::block4x4Solver( a, b, manifold, dt );
	return false;
}