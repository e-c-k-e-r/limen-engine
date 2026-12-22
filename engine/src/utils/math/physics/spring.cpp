#include <limen/utils/math/physics/spring.h>
#include <algorithm>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	// (none: what it falls back on)
	inline Vec normalized( const Vec& v, const Vec& fallback ) { const float n = limen::vector::norm( v ); return n > 1.0e-9f ? v / n : fallback; }
	// the vector in the goal's axes: sideways, up and along
	inline Vec local( const pod::SpringFrame& goal, const Vec& v ) { return { limen::vector::dot( goal.left, v ), limen::vector::dot( goal.up, v ), limen::vector::dot( goal.forward, v ) }; }
}

void limen::physics::spring::reset( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale ) {
	state = pod::SpringState{};
	state.initialized = true;
	state.tip = goal.position + goal.forward * bone.length * scale;
	state.base = state.baseLast = goal.position;
}

bool limen::physics::spring::still( const pod::SpringState& state, float tolerance ) {
	return state.initialized && limen::vector::norm( state.tipVelocity ) < tolerance && limen::vector::norm( state.baseVelocity ) < tolerance;
}

pod::SpringFrame limen::physics::spring::step( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale, const pod::Vector3f& down, float dt, const pod::SpringCollider* colliders, size_t count ) {
	const Vec goalBase = goal.position;
	const float boneLength = bone.length * scale;
	const Vec goalTip = goalBase + goal.forward * boneLength;
	if ( !state.initialized ) limen::physics::spring::reset( bone, state, goal, scale );

	pod::SpringFrame out = goal;
	if ( dt <= 0.0f ) return out;

	if ( bone.flags & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID ) ) {
		// gravity, and the springs of the flexible bone, which pull in the bone's own axes
		Vec acceleration = down * bone.gravity;
		if ( bone.flags & pod::SpringBone::FLEXIBLE ) {
			const Vec error = local( goal, goalTip - state.tip );
			const Vec velocity = local( goal, state.tipVelocity );
			const float yaw = bone.yawStiffness * error.x - bone.yawDamping * velocity.x;
			const float pitch = bone.pitchStiffness * error.y - bone.pitchDamping * velocity.y;
			acceleration = acceleration + goal.left * yaw + goal.up * pitch;
			if ( !( bone.flags & pod::SpringBone::LENGTH ) ) {
				const float along = bone.alongStiffness * error.z - bone.alongDamping * velocity.z;
				acceleration = acceleration + goal.forward * along;
			}
		}
		state.tipVelocity = state.tipVelocity + acceleration * dt;
		state.tip = state.tip + state.tipVelocity * dt;

		// the constraints: the tip is put back on the plane of the limit it is past, and does not move
		if ( bone.flags & ( pod::SpringBone::YAW | pod::SpringBone::PITCH ) ) {
			Vec along = state.tip - goalBase;
			Vec localAlong = local( goal, along );
			if ( bone.flags & pod::SpringBone::YAW ) {
				const float error = std::atan2( localAlong.x, localAlong.z );
				float limit = 0.0f;
				bool atLimit = false;
				if ( error < bone.minYaw ) { atLimit = true; limit = bone.minYaw; }
				else if ( error > bone.maxYaw ) { atLimit = true; limit = bone.maxYaw; }
				if ( atLimit ) {
					const float s = std::sin( limit ), c = std::cos( limit );
					const Vec limitForward = goal.left * s + goal.forward * c;
					state.tip = goalBase + goal.up * limen::vector::dot( goal.up, along ) + limitForward * limen::vector::dot( limitForward, along );
					state.tipVelocity = {};
					along = state.tip - goalBase;
					localAlong = local( goal, along );
				}
			}
			if ( bone.flags & pod::SpringBone::PITCH ) {
				const float error = std::atan2( localAlong.y, localAlong.z );
				float limit = 0.0f;
				bool atLimit = false;
				if ( error < bone.minPitch ) { atLimit = true; limit = bone.minPitch; }
				else if ( error > bone.maxPitch ) { atLimit = true; limit = bone.maxPitch; }
				if ( atLimit ) {
					const float s = std::sin( limit ), c = std::cos( limit );
					const Vec limitForward = goal.up * s + goal.forward * c;
					state.tip = goalBase + goal.left * limen::vector::dot( goal.left, along ) + limitForward * limen::vector::dot( limitForward, along );
					state.tipVelocity = {};
				}
			}
		}

		Vec forward = normalized( state.tip - goalBase, goal.forward );
		if ( bone.flags & pod::SpringBone::ANGLE ) { // no further from the goal than an angle
			const float cosine = std::clamp( limen::vector::dot( forward, goal.forward ), -1.0f, 1.0f );
			if ( std::acos( cosine ) > bone.angleLimit ) {
				const float farthest = boneLength * std::sin( bone.angleLimit );
				const Vec toGoal = normalized( goalTip - state.tip, goal.forward );
				state.tip = goalTip - toGoal * farthest;
				forward = normalized( state.tip - goalBase, goal.forward );
			}
		}
		if ( bone.flags & pod::SpringBone::LENGTH ) {
			state.tip = goalBase + forward * boneLength;
			state.tipVelocity = state.tipVelocity - forward * limen::vector::dot( state.tipVelocity, forward );
		}

		if ( count > 0 ) {
			Vec normal = {};
			if ( limen::physics::spring::collide( state.tip, 0.0f, colliders, count, &normal ) ) {
				state.tipVelocity = state.tipVelocity - normal * std::min( 0.0f, limen::vector::dot( state.tipVelocity, normal ) );
				forward = normalized( state.tip - goalBase, goal.forward );
				if ( bone.flags & pod::SpringBone::LENGTH ) state.tip = goalBase + forward * boneLength;
			}
		}

		// mirrored frames (mirrored models' bones) are built the other way round
		const bool mirrored = limen::vector::dot( limen::vector::cross( bone.up, bone.forward ), bone.left ) < 0.0f;
		Vec left = mirrored ? limen::vector::cross( forward, goal.up ) : limen::vector::cross( goal.up, forward );
		left = normalized( left, goal.left );
		const Vec up = mirrored ? limen::vector::cross( left, forward ) : limen::vector::cross( forward, left );
		out.left = left; out.up = up; out.forward = forward;
	}

	// base spring pulls the bone's origin to the animation's, kept inside its limits
	if ( bone.flags & pod::SpringBone::BASE ) {
		state.baseAcceleration = state.baseAcceleration + down * bone.baseGravity;
		Vec error = goalBase - state.base;
		state.baseAcceleration = state.baseAcceleration + error * bone.baseStiffness - state.baseVelocity * bone.baseDamping;
		state.baseVelocity = state.baseVelocity + state.baseAcceleration * dt;
		state.base = state.base + state.baseVelocity * dt;
		state.baseAcceleration = {};

		Vec offset = local( goal, state.base - goalBase );
		const Vec velocity = local( goal, state.baseVelocity );
		auto clampAxis = [&]( float& value, float low, float high, float friction, const Vec& a, float va, const Vec& b, float vb ) {
			if ( value < low || value > high ) {
				value = value < low ? low : high;
				state.baseAcceleration = state.baseAcceleration - ( a * va + b * vb ) * friction; // what it slides along the limit against
			}
		};
		clampAxis( offset.x, bone.baseMinimum.x, bone.baseMaximum.x, bone.baseFriction.x, goal.up, velocity.y, goal.forward, velocity.z );
		clampAxis( offset.y, bone.baseMinimum.y, bone.baseMaximum.y, bone.baseFriction.y, goal.left, velocity.x, goal.forward, velocity.z );
		clampAxis( offset.z, bone.baseMinimum.z, bone.baseMaximum.z, bone.baseFriction.z, goal.left, velocity.x, goal.up, velocity.y );
		state.base = goalBase + goal.left * offset.x + goal.up * offset.y + goal.forward * offset.z;

		state.baseVelocity = ( state.base - state.baseLast ) * ( 1.0f / dt );
		state.baseLast = state.base;
		out.position = state.base;
	}
	return out;
}

bool limen::physics::spring::collide( pod::Vector3f& point, float radius, const pod::SpringCollider* colliders, size_t count, pod::Vector3f* normal ) {
	bool moved = false;
	for ( size_t i = 0; i < count; ++i ) {
		const auto& c = colliders[i];
		// the nearest point of the collider's core: the sphere's centre, or the capsule's segment
		Vec core = c.head;
		if ( c.capsule ) {
			const Vec axis = c.tail - c.head;
			const float lengthSquared = limen::vector::dot( axis, axis );
			const float t = lengthSquared > 1.0e-12f ? std::clamp( limen::vector::dot( point - c.head, axis ) / lengthSquared, 0.0f, 1.0f ) : 0.0f;
			core = c.head + axis * t;
		}
		const Vec away = point - core;
		const float distance = limen::vector::norm( away );
		const float reach = c.radius + radius;
		if ( !c.inside ) {
			if ( distance >= reach ) continue;
			const Vec direction = distance > 1.0e-9f ? away * ( 1.0f / distance ) : Vec{ 0, 1, 0 };
			point = core + direction * reach;
			if ( normal ) *normal = direction;
		} else {
			const float inner = std::max( 0.0f, c.radius - radius );
			if ( distance <= inner ) continue;
			const Vec direction = distance > 1.0e-9f ? away * ( 1.0f / distance ) : Vec{ 0, 1, 0 };
			point = core + direction * inner;
			if ( normal ) *normal = direction * -1.0f;
		}
		moved = true;
	}
	return moved;
}

void limen::physics::spring::reset( pod::SpringTail& tail, const pod::Vector3f& at ) {
	tail.initialized = true;
	tail.current = tail.previous = at;
}

pod::Vector3f limen::physics::spring::step( const pod::SpringLink& link, pod::SpringTail& tail, const pod::Vector3f& origin, const pod::Vector3f& direction, float boneLength, const pod::SpringCollider* colliders, size_t count, float dt ) {
	if ( !tail.initialized ) limen::physics::spring::reset( tail, origin + direction * boneLength );
	Vec next = tail.current + ( tail.current - tail.previous ) * ( 1.0f - std::clamp( link.drag, 0.0f, 1.0f ) );
	next = next + direction * link.stiffness * dt;
	next = next + link.gravityDirection * link.gravity * dt;
	// the bone's length, the colliders, and the length again (a collider moved it)
	auto keepLength = [&]( Vec& point ) { point = origin + normalized( point - origin, direction ) * boneLength; };
	keepLength( next );
	if ( count > 0 && limen::physics::spring::collide( next, link.radius, colliders, count ) ) keepLength( next );
	tail.previous = tail.current;
	tail.current = next;
	return next;
}
