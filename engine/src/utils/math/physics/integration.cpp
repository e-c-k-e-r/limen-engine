#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/narrowphase.h>

pod::SolverBodyContext impl::solverBodyContext( const pod::PhysicsBody& body ) {
	return { body.inverseMass == 0.0f ? 0.0f : body.inverseMass, impl::computeWorldInverseInertia( body ) };
}

float impl::computeEffectiveMass( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::JacobianRow& row ) {
	float inverseMass = a.invM + b.invM;
	float angularTerm = 0.0f;

	if ( a.invM > 0.0f ) {
		auto crossA = limen::vector::cross(row.rA, row.n);
		auto I_crossA = limen::matrix::multiply(a.invI, crossA);
		angularTerm += limen::vector::dot(limen::vector::cross(I_crossA, row.rA), row.n);
	}
	if ( b.invM > 0.0f ) {
		auto crossB = limen::vector::cross(row.rB, row.n);
		auto I_crossB = limen::matrix::multiply(b.invI, crossB);
		angularTerm += limen::vector::dot(limen::vector::cross(I_crossB, row.rB), row.n);
	}

	return inverseMass + angularTerm;
}
// to-do: convert below to just use the above
float impl::computeEffectiveMass( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& n ) {
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );
	auto row = pod::JacobianRow{ rA, rB, n };
	return impl::computeEffectiveMass( ctxA, ctxB, row );
}

float impl::computeMassMatrixLine( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::JacobianRow& rowI, const pod::JacobianRow& rowJ ) {
	float termLinear = (a.invM + b.invM) * limen::vector::dot(rowI.n, rowJ.n);
	float angularTerm = 0.0f;

	if ( a.invM > 0.0f ) {
		pod::Vector3f raXnj = limen::vector::cross(rowJ.rA, rowJ.n);
		pod::Vector3f Ia_raXnj = limen::matrix::multiply( a.invI, raXnj );
		pod::Vector3f crossA = limen::vector::cross(Ia_raXnj, rowI.rA);
		angularTerm += limen::vector::dot(rowI.n, crossA);
	}

	if ( b.invM > 0.0f ) {
		pod::Vector3f rbXnj = limen::vector::cross(rowJ.rB, rowJ.n);
		pod::Vector3f Ib_rbXnj = limen::matrix::multiply( b.invI, rbXnj );
		pod::Vector3f crossB = limen::vector::cross(Ib_rbXnj, rowI.rB);
		angularTerm += limen::vector::dot(rowI.n, crossB);
	}

	return termLinear + angularTerm;
}
float impl::computeAngularMassMatrixLine( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::Vector3f& n_i, const pod::Vector3f& n_j ) {
	float kVal = 0.0f;
	if ( a.invM > 0.0f ) kVal += limen::vector::dot(n_i, limen::matrix::multiply(a.invI, n_j));
	if ( b.invM > 0.0f ) kVal += limen::vector::dot(n_i, limen::matrix::multiply(b.invI, n_j));
	return kVal;
}

void impl::applyImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		a.velocity -= impulse * a.inverseMass;
		pod::Matrix3f invIa = impl::computeWorldInverseInertia( a );
		a.angularVelocity -= limen::matrix::multiply( invIa, limen::vector::cross(rA, impulse) );
	}
	if ( b.inverseMass != 0.0f ) {
		b.velocity += impulse * b.inverseMass;
		pod::Matrix3f invIb = impl::computeWorldInverseInertia( b );
		b.angularVelocity += limen::matrix::multiply( invIb, limen::vector::cross(rB, impulse) );
	}
}
namespace {
	// turns a body by a rotation vector about its centre of mass (see rotateAboutCenter)
	void turn( pod::PhysicsBody& body, const pod::Vector3f& rotation ) {
		float angle2 = limen::vector::magnitude( rotation );
		if ( angle2 <= EPS2 ) return;
		float angle = std::sqrt( angle2 );
		impl::rotateAboutCenter( body, limen::quaternion::axisAngle( rotation / angle, angle ) );
	}
}
void impl::applyPositionImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		auto ctx = impl::solverBodyContext( a );
		a.transform->position -= impulse * ctx.invM;
		turn( a, limen::matrix::multiply( ctx.invI, limen::vector::cross( rA, -impulse ) ) );
	}
	if ( b.inverseMass != 0.0f ) {
		auto ctx = impl::solverBodyContext( b );
		b.transform->position += impulse * ctx.invM;
		turn( b, limen::matrix::multiply( ctx.invI, limen::vector::cross( rB, impulse ) ) );
	}
}
void impl::applyAngularPositionImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) turn( a, limen::matrix::multiply( impl::solverBodyContext( a ).invI, -impulse ) );
	if ( b.inverseMass != 0.0f ) turn( b, limen::matrix::multiply( impl::solverBodyContext( b ).invI, impulse ) );
}

void impl::applyPseudoImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		a.pseudoVelocity -= impulse * a.inverseMass;
		pod::Matrix3f invIa = impl::computeWorldInverseInertia( a );
		a.pseudoAngularVelocity -= limen::matrix::multiply( invIa, limen::vector::cross(rA, impulse) );
	}
	if ( b.inverseMass != 0.0f ) {
		b.pseudoVelocity += impulse * b.inverseMass;
		pod::Matrix3f invIb = impl::computeWorldInverseInertia( b );
		b.pseudoAngularVelocity += limen::matrix::multiply( invIb, limen::vector::cross(rB, impulse) );
	}
}


// accumulates then applies the change in impulse given an impulse direction and magnitude
void impl::applyImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& direction, float magnitude,
	float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( magnitude, accumulatedImpulse, minLimit, maxLimit );
	impl::applyImpulseTo( a, b, rA, rB, direction * j );
}

// accumulates then applies the change in impulse given an impulse vector
void impl::applyImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( impulse, accumulatedImpulse, minLimit, maxLimit );
	impl::applyImpulseTo( a, b, rA, rB, j );
}

void impl::applyPseudoImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& direction, float magnitude,
	float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( magnitude, accumulatedImpulse, minLimit, maxLimit );
	impl::applyPseudoImpulseTo( a, b, rA, rB, direction * j );
}

void impl::applyPseudoImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( impulse, accumulatedImpulse, minLimit, maxLimit );
	impl::applyPseudoImpulseTo( a, b, rA, rB, j );
}

// accumulates an scalar impulse
float impl::accumulateImpulseTo(
	float magnitude, float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto jOld = accumulatedImpulse;
	auto jNew = std::clamp( jOld + magnitude, minLimit, maxLimit );
	auto jDelta = jNew - jOld;
	accumulatedImpulse = jNew;

	return jDelta;
}
// accumulates an impulse vector
pod::Vector3f impl::accumulateImpulseTo(
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto jOld = accumulatedImpulse;
	auto jNew = limen::vector::clamp( jOld + impulse, minLimit, maxLimit );
	auto jDelta = jNew - jOld;
	accumulatedImpulse = jNew;

	return jDelta;
}

// per-body damping v *= 1 - damping * dt, rolling resistance is solved with contacts
void impl::applyDamping( pod::PhysicsBody& body, float dt ) {
	if ( body.inverseMass == 0.0f ) return;
	if ( body.linearDamping > 0.0f ) body.velocity *= std::max( 0.0f, 1.0f - body.linearDamping * dt );
	if ( body.angularDamping > 0.0f && limen::vector::magnitude( body.angularVelocity ) >= EPS2 ) body.angularVelocity *= std::max( 0.0f, 1.0f - body.angularDamping * dt );
}

// snap velocity for grounded bodies
void impl::snapVelocity( pod::PhysicsBody& body, float dt, float threshold ) {
	if ( !body.activity.grounded || !body.activity.awake || body.inverseMass == 0.0f ) return;

	float threshold2 = threshold * threshold;
	// snap velocity if body is grounded and nearly still
	float linSpeed2 = limen::vector::magnitude( body.velocity );
	float angSpeed2 = limen::vector::magnitude( body.angularVelocity );

	// cancel out vertical component (|vy| is not squared, compare against the unsquared threshold)
	if ( fabs(body.velocity.y) < threshold ) body.velocity.y = 0.0f;
	// cancel out velocity entirely
	if ( linSpeed2 < threshold2 ) body.velocity = {};
	// cancel out rotational velocity entirely
	if ( angSpeed2 < threshold2 ) body.angularVelocity = {};
}

void impl::integrateKinematic( pod::PhysicsBody& body, float dt ) {
	if ( !body.activity.awake || body.inverseMass != 0.0f ) return;

	auto& transform = *body.transform;

	transform.position += body.velocity * dt;

	float angularSpeed2 = limen::vector::magnitude( body.angularVelocity );
	if ( angularSpeed2 > EPS2 ) {
		float angularSpeed = std::sqrt( angularSpeed2 );
		pod::Quaternion<> dq = limen::quaternion::axisAngle( body.angularVelocity / angularSpeed, angularSpeed * dt );
		limen::transform::rotate( transform, dq );
	}
}

namespace {
	thread_local const pod::PhysicsBody* moving = nullptr; // (what integrate's way ahead is looked along for)
	bool meets( const pod::PhysicsBody& other ) { return !moving || !impl::spares( *moving, other ); }
}
void impl::integrate( pod::PhysicsBody& body, float dt ) {
	// only integrate awake and dynamic bodies
	if ( !body.activity.awake || body.inverseMass == 0.0f ) return;

	auto& world = *body.world;
	auto& transform = *body.transform;
	auto fT = limen::transform::flatten( transform );
	auto gravity = limen::physics::getGravity( body );

	if ( body.activity.referenceFrame && !body.activity.constraints ) {
		// (its ground's where it stands, and a massless one's move this step: what it was carried at)
		const auto* frame = body.activity.referenceFrame;
		auto ref = limen::physics::groundVelocity( body ) + ( frame->inverseMass == 0.0f ? frame->moved.velocity : pod::Vector3f{} );
		// (off it no faster than it moves, out of it along its slant: one walking up a ramp keeps its climb, which a cap on its rise took away each step)
		const auto n = body.activity.groundNormal;
		const float away = limen::vector::dot( body.velocity - ref, n );
		if ( away > 1.0f ) {
			body.activity.referenceFrame = NULL;
		} else if ( away > 0.0f ) body.velocity -= n * away;
	}


	// move with the velocity the last solve left, then add this step's acceleration for the solver to cancel
	// with gravity added first the position still went: a body held still on a slope crept down g sin(theta) dt^2 a step, one on a floor sank g dt^2
	const auto previousVelocity = body.velocity;
	const auto previousAngularVelocity = body.angularVelocity;

	impl::applyMedia( body, dt );

	// linear integration
	pod::Vector3f acceleration = (body.forceAccumulator * body.inverseMass);
	acceleration += gravity; // apply gravity
	acceleration *= body.linearFactor;

	body.velocity += acceleration * dt;
	body.velocity = body.velocity * body.linearFactor;
	impl::dampInMedia( body, dt );

	// angular integration
	{
		pod::Matrix3f R = limen::quaternion::matrix3( fT.orientation );
		pod::Vector3f localTorque = limen::matrix::multiply( limen::matrix::transpose(R), body.torqueAccumulator );

		pod::Vector3f localAngAccel = (localTorque * body.inverseInertiaTensor) * body.angularFactor;
		body.angularVelocity += limen::matrix::multiply( R, localAngAccel ) * dt;
		if ( !body.drive.active ) body.angularVelocity = body.angularVelocity * body.angularFactor; // (a driven one's turn is its drive's: applyDrive)
	}

	// update position: a fast body stops at what is still in its way rather than going through it (a thin prop punted at a wall: a mesh's faces have
	// no inside, and once its middle is past one it is pushed out the far side): its middle goes no nearer than its smallest half-size, its speed into it
	// taken out, the contact there next step's
	pod::Vector3f move = previousVelocity * dt;
	if ( !( body.collider.category & pod::Collider::CATEGORY_CHARACTER ) && ( body.collider.mask & pod::Collider::CATEGORY_STATIC ) ) {
		const float distance = limen::vector::norm( move );
		const pod::Vector3f extent = ( body.bounds.max - body.bounds.min ) * 0.5f;
		const float smallest = std::max( 0.005f, std::min( { extent.x, extent.y, extent.z } ) );
		if ( distance > smallest * 0.5f ) {
			const pod::Vector3f way = move / distance;
			// (not what it never meets: a turret's slug starts inside the turret that fired it)
			::moving = &body;
			const auto hit = limen::physics::rayCast( pod::Ray{ ( body.bounds.min + body.bounds.max ) * 0.5f, way }, world, &body, distance + smallest, pod::Collider::CATEGORY_STATIC, &::meets );
			if ( hit.hit && hit.contact.penetration - smallest < distance ) {
				move = way * std::max( 0.0f, hit.contact.penetration - smallest );
				const pod::Vector3f facing = limen::vector::dot( hit.contact.normal, way ) > 0.0f ? -hit.contact.normal : hit.contact.normal; // (toward it)
				const float into = limen::vector::dot( body.velocity, facing );
				if ( into < 0.0f ) body.velocity -= facing * into;
			}
		}
	}
	transform.position += move;

	// update orientation
	float angularSpeed2 = limen::vector::magnitude( previousAngularVelocity );
	if ( angularSpeed2 > EPS2 ) {
		float angularSpeed = std::sqrt( angularSpeed2 );
		pod::Quaternion<> dq = limen::quaternion::axisAngle( previousAngularVelocity / angularSpeed, angularSpeed * dt);
		impl::rotateAboutCenter( body, dq );
	}

	// pseudo-impulse position correction
	if ( !limen::physics::settings.ngsPositionSolver ) {
		transform.position += body.pseudoVelocity * dt;

		float pseudoAngularSpeed2 = limen::vector::magnitude( body.pseudoAngularVelocity );
		if ( pseudoAngularSpeed2 > EPS ) {
			float pseudoAngularSpeed = std::sqrt( pseudoAngularSpeed2 );
			pod::Vector3f axis = body.pseudoAngularVelocity / pseudoAngularSpeed;

			float clampedSpeed = std::min(pseudoAngularSpeed, (2.0f * M_PI / 180.0f) / dt);
			pod::Quaternion<> dq = limen::quaternion::axisAngle( axis, clampedSpeed * dt );
			impl::rotateAboutCenter( body, dq );
		}
		
		// reset
		body.pseudoAngularVelocity = {};
		body.pseudoVelocity = {};
	}

	// reset accumulators
	body.forceAccumulator = {};
	body.torqueAccumulator = {};

	// damping
	impl::applyDamping( body, dt );
	impl::applyDrive( body, dt );

	// update activity state
	impl::updateActivity( body, dt );
}

// a driven body's velocities close what is left of the way to its drive's pose in its time (a step at least): its centre of mass to where the pose
// puts it, and its turn the short way; what the step's contacts then leave of them is what moves it next
void impl::applyDrive( pod::PhysicsBody& body, float dt ) {
	auto& drive = body.drive;
	if ( !drive.active || dt <= 0.0f ) return;
	const float arrive = std::max( drive.arrive, dt );
	// (as getTransform puts its centre from its own transform)
	pod::Transform<> pose = *body.transform;
	pose.position = drive.position;
	pose.orientation = drive.orientation;
	pose.reference = NULL;
	pod::Transform<> centre = { .position = body.offsetPosition, .orientation = body.offsetOrientation, .scale = { 1, 1, 1 }, .reference = &pose };
	pod::Vector3f velocity = ( limen::transform::flatten( centre ).position - impl::getTransform( body ).position ) / arrive;
	const float speed = limen::vector::norm( velocity );
	if ( drive.speed > 0.0f && speed > drive.speed ) velocity *= drive.speed / speed;
	body.velocity = velocity * body.linearFactor;

	auto turn = limen::quaternion::multiply( drive.orientation, limen::quaternion::inverse( body.transform->orientation ) );
	if ( turn.w < 0.0f ) turn = turn * -1.0f;
	const float half = std::sqrt( turn.x * turn.x + turn.y * turn.y + turn.z * turn.z );
	pod::Vector3f angular = {};
	if ( half > EPS ) {
		const float angle = 2.0f * std::atan2( half, turn.w );
		float rate = angle / arrive;
		if ( drive.turn > 0.0f && rate > drive.turn ) rate = drive.turn;
		angular = pod::Vector3f{ turn.x, turn.y, turn.z } * ( rate / half );
	}
	body.angularVelocity = angular; // (its locks aside: what a tool holds turns as it is held, a creature standing upright too; contacts still turn it not)
}