#include "../../volume/behavior.h"
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/record/entity.h>
#include "../input/behavior.h"
#include "../camera/behavior.h"

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/ext/json/json.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/camera/camera.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// noclip: no gravity and no collisions, else a player's body
	void noclip( pod::PhysicsBody& body, bool noclipped ) {
		if ( noclipped ) limen::physics::setGravity( body, pod::Vector3f{0,0,0} );
		else limen::physics::setGravity( body );
		limen::physics::setColliderCategory( body, noclipped ? "NONE" : "PLAYER" );
		limen::physics::setColliderMask( body, noclipped ? "NONE" : "PLAYER" );
	}
	// its capsule as crouching makes it, `crouch` metres shorter with its feet where they were, or as it stands; false for a body not a capsule
	bool crouched( pod::PhysicsBody& body, float crouch, bool crouching ) {
		if ( body.collider.type != pod::ShapeType::CAPSULE ) return false;
		const float half = crouch * 0.5f / impl::getTransform( body ).scale.y; // in its body's units, which its scale makes the world's
		body.collider.capsule.up.y += crouching ? -half : half;
		body.offsetPosition.y += crouching ? half : -half;
		return true;
	}
	// room for it to stand (Source's CanUnduck): the crouch's height clear over its head, at its middle and about it; in the air, under its feet (it
	// stands into them there)
	bool roomToStand( pod::PhysicsBody& body, float crouch, bool floored ) {
		const auto& b = body.bounds;
		const pod::Vector3f mid = ( b.min + b.max ) * 0.5f;
		const float r = std::min( b.max.x - b.min.x, b.max.z - b.min.z ) * 0.35f;
		const float y = floored ? b.max.y - 0.02f : b.min.y + 0.02f;
		const pod::Vector3f way = { 0, floored ? 1.0f : -1.0f, 0 };
		for ( const auto& [ dx, dz ] : { std::pair<float, float>{ 0, 0 }, { r, 0 }, { -r, 0 }, { 0, r }, { 0, -r } } ) {
			const auto hit = limen::physics::rayCast( pod::Ray{ pod::Vector3f{ mid.x + dx, y, mid.z + dz }, way }, body, crouch + 0.02f, (uint32_t) ( pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC ) );
			if ( hit.hit && hit.contact.penetration < crouch + 0.02f ) return false;
		}
		return true;
	}
	enum : uint8_t { CROUCHING = 1, CLIMBING = 2, SETTLING = 4 }; // its record's
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerMovementBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerMovementBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this (&self)

void limen::PlayerMovementBehavior::initialize(limen::Object& self) {
	auto& metadata = this->getComponent<limen::PlayerMovementBehavior::State>();
	limen::description::load( self, metadata );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( metadata ); // crouched, on a ladder, in a save's player

	if ( metadata.noclipped ) ::noclip( this->getComponent<pod::PhysicsBody>(), true );
}

void limen::PlayerMovementBehavior::tick(limen::Object& self) {
	if ( !this->hasComponent<limen::PlayerInputBehavior::State>() ) return;
	// dead: it does not move itself (PlayerLifeBehavior shows its death, and brings it back)
	if ( this->hasComponent<limen::HealthBehavior::State>() && this->getComponent<limen::HealthBehavior::State>().run.dead ) return;

	auto& input = this->getComponent<limen::PlayerInputBehavior::State>();
	auto& metadata = this->getComponent<limen::PlayerMovementBehavior::State>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& physicsBody = this->getComponent<pod::PhysicsBody>();

	auto& camera = this->getComponent<pod::Camera>();
	auto& cameraTransform = camera.transform;
	// this tick's time: it ticks each frame, its pushes, friction and timers by the second however fast the frames come
	const float dt = limen::physics::time::delta;
	
	auto cameraAxes = limen::transform::axes( cameraTransform );
	auto axes = limen::transform::axes( transform );

	/*if ( metadata.camera.fixed ) {
		axes = limen::transform::axes( cameraTransform );
		axes.forward.y = 0;
		axes.forward = limen::vector::normalize( axes.forward );
	}
	else*/ if ( metadata.noclipped || physicsBody.gravity == pod::Vector3f{0,0,0} ){
		axes.forward.y += cameraAxes.forward.y;
		axes.forward = limen::vector::normalize( axes.forward );
	}

	// its ground carries it, a lift, a train: velocity here is relative to the ground's, added back when set
	// on last tick's ground the ground's motion carries it whole; on a new ground it keeps its own relative velocity, slowed by friction as on the floor
	const auto* on = physicsBody.object && !metadata.noclipped ? physicsBody.activity.referenceFrame : nullptr;
	const size_t onUid = on && on->object ? on->object->uid() : 0;
	const pod::Vector3f ground = on ? limen::physics::groundVelocity( physicsBody ) : pod::Vector3f{};
	physicsBody.velocity -= onUid && onUid == metadata.ground.uid ? metadata.ground.velocity : ground;
	metadata.ground.uid = onUid;
	metadata.ground.velocity = ground;

	bool wasFloored = metadata.floored;
	metadata.deltaCrouch = false;
	metadata.floored = metadata.noclipped;
	if ( !metadata.floored ) {
		if ( physicsBody.activity.grounded ) {
			metadata.floored = true;
		}
	}
	if ( physicsBody.gravity == pod::Vector3f{0,0,0} ) metadata.noclipped = true;

	{
		TIMER(0.25, input.noclipToggle) {
			bool state = !metadata.noclipped;
			metadata.noclipped = state;
			::noclip( physicsBody, state );
			LIMEN_MSG_DEBUG_IN(Scene, "{}abled noclip: {}", (state ? "En" : "Dis"), limen::vector::toString(transform.position));
		}
	}

	float currentSpeed = metadata.settings.move;
	if ( input.run ) currentSpeed = metadata.settings.run;
	else if ( input.walk ) currentSpeed = metadata.settings.walk;

	currentSpeed *= input.magnitude;

	float currentFriction = this->getComponent<limen::ObjectBehavior::State>().physics.friction; // its body's floor friction
	if ( metadata.noclipped ) currentSpeed *= 1.5f;
	if ( !metadata.floored || metadata.noclipped ) currentFriction = 1.0f;
	if ( metadata.noclipped ) physicsBody.velocity = {};

	pod::Vector3f target = (axes.forward * input.movement.y) + (axes.right * input.movement.x);
	if (limen::vector::norm(target) > 0) {
		target = limen::vector::normalize(target);
	}

	// in water: over half under a surface moves where it looks like a swimmer, jump and crouch are up and down
	// the step holds it up and slows it
	metadata.swimming = !metadata.noclipped && physicsBody.water.kind == pod::Medium::WATER && physicsBody.water.submerged >= 0.55f;
	if ( metadata.swimming ) {
		metadata.climbing = false;
		pod::Vector3f lookForward = axes.forward; lookForward.y += cameraAxes.forward.y;
		if ( limen::vector::norm(lookForward) > 0 ) lookForward = limen::vector::normalize(lookForward);
		pod::Vector3f swim = (lookForward * input.movement.y) + (axes.right * input.movement.x);
		if ( input.jump ) swim += pod::Vector3f{ 0, 1, 0 };
		if ( input.crouch ) swim -= pod::Vector3f{ 0, 1, 0 };
		if ( limen::vector::norm(swim) > 0 ) swim = limen::vector::normalize(swim);
		const float speed = metadata.settings.swim * ( input.run ? 1.5f : 1.0f );
		physicsBody.velocity += swim * std::clamp( speed - limen::vector::dot(physicsBody.velocity, swim), 0.0f, speed * 10.0f * dt );
		if ( input.jump && physicsBody.water.depth < 0.35f ) physicsBody.velocity.y = std::max( physicsBody.velocity.y, metadata.settings.swim * 1.8f );
		metadata.walking = input.movement.x != 0 || input.movement.y != 0;
		metadata.running = input.run;
		if ( physicsBody.object ) limen::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
		else transform.position += physicsBody.velocity * dt;
		return;
	}

	// ladders are taken by `use` or walking at them, as in Source: toward the face goes up
	pod::Vector3f lookFlat = axes.forward; lookFlat.y = 0;
	if ( limen::vector::norm(lookFlat) > 0 ) lookFlat = limen::vector::normalize(lookFlat);
	pod::Vector3f wish = target; wish.y = 0; // walk direction
	const bool wishing = limen::vector::norm(wish) > 0.5f;
	if ( wishing ) wish = limen::vector::normalize(wish);
	metadata.release = std::max( 0.0f, metadata.release - dt );

	// where the body holds a ladder: its side, a body width from the ends, shoulder height at the top
	auto takeHold = [&]( const pod::Medium& ladder, const pod::Vector3f& heading ) {
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		const pod::Vector3f centre = ( ladder.min + ladder.max ) * 0.5f, size = ladder.max - ladder.min;
		const float across = limen::vector::dot( at - centre, ladder.normal );
		const float side = std::abs( across ) > 0.05f ? ( across > 0.0f ? 1.0f : -1.0f ) : ( limen::vector::dot( heading, ladder.normal ) <= 0.0f ? 1.0f : -1.0f );
		const pod::Vector3f face = ladder.normal * side;
		pod::Vector3f along = limen::vector::cross( pod::Vector3f{ 0, 1, 0 }, face );
		if ( limen::vector::norm(along) > 0 ) along = limen::vector::normalize(along);
		const float thickness = std::abs( ladder.normal.x ) * size.x + std::abs( ladder.normal.z ) * size.z, length = std::abs( along.x ) * size.x + std::abs( along.z ) * size.z;
		const float room = std::max( 0.0f, 0.5f * length - 0.35f );
		const float s = std::clamp( limen::vector::dot( at - centre, along ), -room, room );
		const float feetBelow = at.y - physicsBody.bounds.min.y;
		const float feet = std::clamp( at.y - feetBelow, ladder.min.y + 0.1f, std::max( ladder.min.y + 0.1f, ladder.max.y - 0.9f ) );
		metadata.mountAt = centre + face * ( 0.5f * thickness + 0.15f ) + along * s;
		metadata.mountAt.y = feet + feetBelow;
		metadata.mountOther = centre - face * ( 0.5f * thickness + 0.15f ) + along * s;
		metadata.mountOther.y = metadata.mountAt.y;
		metadata.mounting = 0.8f;
		metadata.climbsOn = false;
	};

	// off a ladder to the place to step off to before the look (Source's info_ladder_dismount, ExitLadderViaDismountNode: within 100 units, the
	// look's way within 60 degrees, the most so); false: none
	auto dismount = [&]( const pod::Medium& held ) {
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		const float feet = physicsBody.bounds.min.y, feetBelow = at.y - feet;
		float best = 0.5f; int32_t chosen = -1;
		for ( uint8_t i = 0; i < held.dismountCount; ++i ) {
			pod::Vector3f to = held.dismounts[i] - pod::Vector3f{ at.x, feet, at.z };
			if ( limen::vector::norm( to ) > 2.54f ) continue;
			to.y = 0.0f;
			const float d = limen::vector::norm( to );
			const float dot = d > 1.0e-3f ? limen::vector::dot( to / d, lookFlat ) : 1.0f;
			if ( dot < best ) continue;
			best = dot; chosen = i;
		}
		if ( chosen < 0 ) return false;
		metadata.climbing = false;
		metadata.release = 0.8f;
		metadata.dismounting = true;
		metadata.mountAt = metadata.mountOther = held.dismounts[chosen] + pod::Vector3f{ 0, feetBelow + 0.03f, 0 };
		metadata.mounting = 0.8f;
		return true;
	};
	// `use` takes hold of a ladder in reach, walking onto the top of one holds it without climbing; on one, it steps off to a place to, else lets go
	const bool usePressed = input.use && !metadata.useHeld;
	metadata.useHeld = input.use;
	if ( metadata.noclipped || input.jump ) metadata.mounting = 0.0f;
	if ( usePressed && !metadata.noclipped ) {
		pod::Medium ladder;
		if ( metadata.climbing ) {
			pod::Medium held;
			if ( !( physicsBody.world && limen::physics::mediumOf( *physicsBody.world, physicsBody.ladder.id, held ) && dismount( held ) ) ) {
				metadata.climbing = false;
				metadata.release = 0.5f;
			}
		} else if ( metadata.mounting <= 0.0f && limen::physics::findLadder( physicsBody, 1.5f, ladder ) ) {
			takeHold( ladder, lookFlat );
		}
	} else if ( wishing && !metadata.noclipped && !metadata.climbing && metadata.mounting <= 0.0f && metadata.release <= 0.0f ) {
		pod::Medium ladder;
		// one with places to step off to: walked at forward, looking within 15 degrees of its middle line, within 32 units of it across, not strafing,
		// taken as `use` takes it (Half-Life 2's CheckLadderAutoMountCone; sv_ladder_useonly is 0), from the floor under its foot too (one whose
		// foot is over the floor, as a brush ladder is walked onto)
		if ( input.movement.y > 0.0f && std::abs( input.movement.x ) < 0.01f && limen::physics::findLadder( physicsBody, 0.81f, ladder ) && ladder.dismountCount > 0 ) {
			const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
			const float feet = physicsBody.bounds.min.y;
			pod::Vector3f to = { 0.5f * ( ladder.min.x + ladder.max.x ) - at.x, 0.0f, 0.5f * ( ladder.min.z + ladder.max.z ) - at.z };
			const float across = limen::vector::norm( to );
			const bool reached = feet >= ladder.min.y - ( physicsBody.bounds.max.y - physicsBody.bounds.min.y ) && feet <= ladder.max.y;
			if ( reached && across < 0.8128f && across > 1.0e-3f && limen::vector::dot( lookFlat, to / across ) > std::cos( 15.0f * 3.14159265f / 180.0f ) ) { takeHold( ladder, lookFlat ); metadata.climbsOn = true; }
		}
		// (a brush ladder walked onto from above)
		else if ( limen::physics::findLadder( physicsBody, 0.12f, ladder ) && ladder.dismountCount == 0 ) {
			const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
			const float feet = physicsBody.bounds.min.y;
			if ( feet >= 0.5f * ( ladder.min.y + ladder.max.y ) && feet <= ladder.max.y + 0.3f ) {
				pod::Vector3f to = { std::clamp( at.x, ladder.min.x, ladder.max.x ) - at.x, 0.0f, std::clamp( at.z, ladder.min.z, ladder.max.z ) - at.z };
				const bool toward = limen::vector::norm(to) > 0.01f ? limen::vector::dot( wish, limen::vector::normalize(to) ) > 0.6f : std::abs( limen::vector::dot( wish, ladder.normal ) ) > 0.35f;
				if ( toward ) takeHold( ladder, wish );
			}
		}
	}
	if ( metadata.mounting <= 0.0f ) metadata.dismounting = false;
	if ( metadata.mounting > 0.0f && !metadata.climbing ) {
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		if ( !metadata.dismounting && physicsBody.ladder.kind == pod::Medium::CLIMB && physicsBody.ladder.submerged >= 0.15f ) {
			// at the ladder: the climb below holds it on, one walking at it doesn't climb until let go (but one walked at from its foot climbs on)
			metadata.climbing = true;
			metadata.settling = !metadata.climbsOn;
			metadata.climbsOn = false;
			metadata.mounting = 0.0f;
		} else {
			metadata.mounting -= dt;
			const pod::Vector3f to = ( metadata.mounting < 0.4f ? metadata.mountOther : metadata.mountAt ) - at;
			const pod::Vector3f across = { to.x, 0.0f, to.z };
			const float distance = limen::vector::norm( across ), fall = physicsBody.velocity.y;
			physicsBody.velocity = distance > 0.02f ? limen::vector::normalize( across ) * std::min( 4.0f, distance * 12.0f ) : pod::Vector3f{};
			physicsBody.velocity.y = distance > 0.15f ? fall : std::clamp( to.y * 12.0f, -4.0f, 4.0f );
			// (off a ladder to a place above: up to its height first, then across onto it)
			if ( metadata.dismounting && to.y > 0.03f ) { physicsBody.velocity = across * 0.0f; physicsBody.velocity.y = std::clamp( to.y * 12.0f, 1.0f, 4.0f ); }
			metadata.walking = false;
			if ( physicsBody.object ) limen::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
			else transform.position += physicsBody.velocity * dt;
			return;
		}
	}

	// on a ladder: climbed from the side the body is on
	const bool atLadder = !metadata.noclipped && physicsBody.ladder.kind == pod::Medium::CLIMB;
	if ( atLadder ) {
		// `face`: which way the ladder looks, toward the climber
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		const float across = limen::vector::dot( at - physicsBody.ladder.centre, physicsBody.ladder.normal );
		const float side = std::abs( across ) > 0.05f ? ( across > 0.0f ? 1.0f : -1.0f ) : ( limen::vector::dot( wishing ? wish : lookFlat, physicsBody.ladder.normal ) <= 0.0f ? 1.0f : -1.0f );
		const pod::Vector3f face = physicsBody.ladder.normal * side;
		const bool toward = wishing && limen::vector::dot( wish, -face ) > 0.35f;
		if ( metadata.settling && !toward ) metadata.settling = false;
		// look is the camera's pitch on the body's facing, the part toward the face is turned up the face
		const float pitch = std::clamp( cameraAxes.forward.y, -1.0f, 1.0f );
		pod::Vector3f look = lookFlat * std::sqrt( std::max( 0.0f, 1.0f - pitch * pitch ) ); look.y = pitch;
		const pod::Vector3f moved = ( look * input.movement.y + axes.right * input.movement.x ) * metadata.settings.climb;
		const float into = limen::vector::dot( moved, face );
		pod::Vector3f climb = metadata.settling ? pod::Vector3f{} : moved - face * into + pod::Vector3f{ 0, -into, 0 };
		const bool grounded = physicsBody.activity.grounded;
		pod::Medium onto;
		const bool byUse = physicsBody.world && limen::physics::mediumOf( *physicsBody.world, physicsBody.ladder.id, onto ) && onto.dismountCount > 0;
		if ( !metadata.climbing && !byUse && toward && metadata.release <= 0.0f && physicsBody.ladder.submerged >= 0.15f && !( grounded && climb.y <= 0.0f ) ) metadata.climbing = true;
		// a ladder with places to step off to holds its climber within its ends, and at its top steps it off to one as it moves (Source's
		// auto dismount, LadderMove's neardismountnode)
		pod::Medium held;
		const bool holding = metadata.climbing && physicsBody.world && limen::physics::mediumOf( *physicsBody.world, physicsBody.ladder.id, held ) && held.dismountCount > 0;
		if ( holding ) {
			const float feet = physicsBody.bounds.min.y;
			if ( wishing && feet >= held.max.y - 0.9f - 0.15f ) dismount( held );
			if ( metadata.climbing && ( ( feet >= held.max.y - 0.9f && climb.y > 0.0f ) || ( feet <= held.min.y && climb.y < 0.0f ) ) ) climb.y = 0.0f;
		}
		if ( metadata.climbing ) {
			metadata.ladder = face;
			if ( input.jump ) {
				metadata.climbing = false;
				metadata.release = 0.5f;
				physicsBody.velocity = metadata.ladder * metadata.settings.climb * 1.5f + pod::Vector3f{ 0, 2, 0 };
			} else if ( grounded && climb.y <= 0.0f && !holding ) {
				metadata.climbing = false;
			} else {
				// steps add gravity to the velocity set here every tick, so give half back to hold the mean; it slid at 0.08 m/s without
				const pod::Vector3f g = limen::physics::getGravity( physicsBody );
				physicsBody.velocity = climb + pod::Vector3f{ 0, limen::vector::isValid( g ) ? -g.y * limen::physics::time::delta * 0.5f : 0.0f, 0 } - metadata.ladder * 0.3f;
			}
			if ( metadata.climbing || input.jump ) {
				metadata.walking = false;
				if ( physicsBody.object ) limen::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
				else transform.position += physicsBody.velocity * dt;
				return;
			}
		}
	} else if ( metadata.climbing ) {
		metadata.climbing = false;
		metadata.release = 0.6f;
		if ( physicsBody.velocity.y > 0.1f ) physicsBody.velocity = -metadata.ladder * metadata.settings.climb * 0.8f + pod::Vector3f{ 0, 1.5f, 0 };
	}

	// (its friction is what it keeps of its speed each sixtieth of a second)
	const float kept = currentFriction < 1.0f ? std::pow( std::max( currentFriction, 0.0f ), dt * 60.0f ) : currentFriction;
	physicsBody.velocity *= { kept, 1.0f, kept };

	metadata.walking = (input.movement.x != 0 || input.movement.y != 0);
	metadata.running = input.run;

	if ( metadata.walking && !metadata.noclipped && physicsBody.object ) {
		float stepHeight = metadata.settings.stepHeight;

		// its capsule as big as its scale makes it (pod::Collider)
		const auto scale = impl::getTransform( physicsBody ).scale;
		float radius = 0.5f;
		float cylHalfHeight = 1.0f;
		if ( physicsBody.collider.type == pod::ShapeType::CAPSULE ) {
			radius = impl::radiusOf( physicsBody );
			cylHalfHeight = limen::vector::norm(physicsBody.collider.capsule.up * scale);
		}

		pod::Vector3f centerPos = transform.position + physicsBody.offsetPosition * scale;
		float feetY = centerPos.y - (cylHalfHeight + radius);
		// what it stands on, as its body meets it: a player clip too (a ramp over a stair, Test Chamber 11's), which the rays of what is seen miss,
		// so a step down to the stair under it drove it into the ramp; not a trigger
		const uint32_t floors = (uint32_t) physicsBody.collider.mask & ~(uint32_t) pod::Collider::CATEGORY_TRIGGER;

		pod::Vector3f checkDir = target;
		checkDir.y = 0;
		if ( limen::vector::norm(checkDir) > 0.0f ) {
			checkDir = limen::vector::normalize(checkDir);
		}

		bool steppedThisFrame = false;

		// a step just past its front first, then a little further: a stair's tread may be shallower than the further look, which lands on the one
		// over it, too high to step to, and held it at each riser (Test Chamber 11's stairs)
		for ( const float lookAhead : { 0.05f, 0.15f } ) if ( !steppedThisFrame && limen::vector::norm(checkDir) > 0.0f ) {
			pod::Ray highFwdRay;
			highFwdRay.origin = centerPos;
			highFwdRay.origin.y = feetY + stepHeight + 0.1f;
			highFwdRay.direction = checkDir;

			auto highFwdHit = limen::physics::rayCast( highFwdRay, physicsBody, radius + lookAhead + 0.1f, floors );

			if ( highFwdHit.contact.penetration > (radius + lookAhead) ) {
				pod::Ray downRay;
				downRay.origin = centerPos + (checkDir * (radius + lookAhead));
				downRay.origin.y = feetY + stepHeight + 0.1f;
				downRay.direction = -axes.up;

				auto downHit = limen::physics::rayCast( downRay, physicsBody, stepHeight * 1.5f, floors );

				if ( downHit.contact.penetration <= stepHeight * 1.5f ) {
					float floorDot = limen::vector::dot(downHit.contact.normal, axes.up);
					float stairYDifference = downHit.contact.point.y - feetY;

					// (in a portal's opening, any lip at its foot: Source steps up all under its step height, and an opening a hair over the floor is
					// one, which a capsule is held at)
					const float least = physicsBody.portal ? 0.002f : 0.05f;
					if ( floorDot > limen::physics::settings.groundedThreshold ) {
						if ( stairYDifference > least && stairYDifference <= stepHeight ) {
							transform.position.y += stairYDifference;

							if ( this->hasComponent<limen::PlayerCameraBehavior::State>() ) {
								this->getComponent<limen::PlayerCameraBehavior::State>().stairOffset -= stairYDifference;
							}

							if ( physicsBody.velocity.y < 0.0f ) physicsBody.velocity.y = 0.0f;
							metadata.floored = true;
							physicsBody.activity.grounded = true;
							steppedThisFrame = true;
						}
					}
				}
			}
		}

		// commenting this out makes the camera smooth
		bool allowedToSnap = wasFloored || (physicsBody.velocity.y > -3.0f && physicsBody.velocity.y < 0.0f);

		if ( !steppedThisFrame && allowedToSnap && !physicsBody.activity.grounded && physicsBody.velocity.y <= 0.1f ) {
			pod::Vector3f rayOffsets[3] = {
				pod::Vector3f{0, 0, 0},
				checkDir * (radius * 0.4f),
				checkDir * -(radius * 0.4f)
			};

			bool snappedThisFrame = false;

			for ( int i = 0; i < 3; ++i ) {
				if ( snappedThisFrame ) break;

				pod::Ray stickRay;
				stickRay.origin = centerPos + rayOffsets[i];
				stickRay.direction = -axes.up;

				float castDist = (cylHalfHeight + radius) + stepHeight + 0.1f;
				auto stickHit = limen::physics::rayCast( stickRay, physicsBody, castDist, floors );

				if ( stickHit.contact.penetration > 0.0f && stickHit.contact.penetration <= castDist ) {
					float floorDot = limen::vector::dot(stickHit.contact.normal, axes.up);
					float floorY = stickHit.contact.point.y;
					float dropDist = feetY - floorY;

					if ( floorDot > limen::physics::settings.groundedThreshold ) {

						if ( dropDist > 0.01f && dropDist <= stepHeight ) {
							bool shouldSnapDown = true;

							if ( limen::vector::norm(checkDir) > 0.0f ) {
								pod::Ray fwdDownRay;
								fwdDownRay.origin = centerPos + (checkDir * (radius + 0.1f));
								fwdDownRay.origin.y = feetY + stepHeight + 0.1f;
								fwdDownRay.direction = -axes.up;

								float fwdCastDist = stepHeight * 1.5f;
								auto fwdHit = limen::physics::rayCast(fwdDownRay, physicsBody, fwdCastDist, floors);

								if ( fwdHit.contact.penetration > 0.0f && fwdHit.contact.penetration <= fwdCastDist ) {
									float fwdDropDist = feetY - fwdHit.contact.point.y;

									if ( fwdDropDist >= -0.25f && fwdDropDist <= 0.05f ) {
										shouldSnapDown = false;
									}
								}
							}

							if ( shouldSnapDown ) {
								float hSpeed = limen::vector::norm(pod::Vector3f{physicsBody.velocity.x, 0.0f, physicsBody.velocity.z});
								if ( hSpeed < 1.0f ) hSpeed = currentSpeed;
								physicsBody.velocity.y = -hSpeed * 1.5f;

								if ( limen::vector::norm(target) > 0.0f ) {
									physicsBody.velocity.x = target.x * currentSpeed;
									physicsBody.velocity.z = target.z * currentSpeed;
								}

								metadata.floored = true;
								physicsBody.activity.grounded = true;
								snappedThisFrame = true;
							}
						}
					}
				}
			}
		}
	}

	// in the air, Portal's way (portal_gamemovement.cpp's AirMove): a fling is not undone by holding against it (along each axis it goes faster than
	// 3.81 m/s along, of 7.62 across: Source's MIN_FLING_SPEED), and a fall toward an open floor portal below, looking down and not steering, is
	// steered to its middle (FunnelIntoPortal), its sideways way dropped in the last 0.2 m for a clean fling
	bool funneled = false;
	if ( !metadata.floored && !metadata.noclipped && physicsBody.object ) {
		constexpr float FLING = 7.62f; // (300 units a second)
		const float across = std::sqrt( physicsBody.velocity.x * physicsBody.velocity.x + physicsBody.velocity.z * physicsBody.velocity.z );
		if ( across > FLING ) {
			if ( ( physicsBody.velocity.x > FLING * 0.5f && target.x < 0.0f ) || ( physicsBody.velocity.x < -FLING * 0.5f && target.x > 0.0f ) ) target.x = 0.0f;
			if ( ( physicsBody.velocity.z > FLING * 0.5f && target.z < 0.0f ) || ( physicsBody.velocity.z < -FLING * 0.5f && target.z > 0.0f ) ) target.z = 0.0f;
		} else if ( cameraAxes.forward.y <= -0.1f && limen::vector::norm( pod::Vector3f{ input.movement.x, 0.0f, input.movement.y } ) <= 0.15f && physicsBody.velocity.y <= -4.19f && physicsBody.world ) {
			const auto feet = pod::Vector3f{ transform.position.x, physicsBody.bounds.min.y, transform.position.z };
			for ( const auto& portal : limen::physics::getPortals( *physicsBody.world ) ) {
				if ( !portal.partner || portal.partner == portal.id ) continue;
				if ( limen::quaternion::rotate( portal.orientation, pod::Vector3f{ 0, 0, 1 } ).y < 0.8f ) continue;
				const auto to = portal.position - feet;
				if ( to.y < -13.0f || to.y > 0.0f ) continue;
				// (within half again its width and height, flat)
				auto right = limen::quaternion::rotate( portal.orientation, pod::Vector3f{ 1, 0, 0 } ), up = limen::quaternion::rotate( portal.orientation, pod::Vector3f{ 0, 1, 0 } );
				right.y = up.y = 0.0f;
				if ( limen::vector::norm( right ) < 1.0e-4f || limen::vector::norm( up ) < 1.0e-4f ) continue;
				right = limen::vector::normalize( right ); up = limen::vector::normalize( up );
				if ( std::fabs( limen::vector::dot( to, right ) ) > portal.half.x * 1.5f || std::fabs( limen::vector::dot( to, up ) ) > portal.half.y * 1.5f ) continue;
				if ( to.y > -0.2f ) { physicsBody.velocity.x = physicsBody.velocity.z = 0.0f; target = {}; break; }
				const pod::Vector3f funnel = { to.x * 6.0f - physicsBody.velocity.x, 0.0f, to.z * 6.0f - physicsBody.velocity.z };
				if ( limen::vector::norm( funnel ) > 1.0e-4f ) { target = limen::vector::normalize( funnel ); funneled = true; }
				break;
			}
		}
	}

	if ( metadata.walking || funneled ) {
		float factor = metadata.floored ? 1.0f : metadata.settings.air;
		if ( metadata.noclipped ) {
			physicsBody.velocity += target * currentSpeed * 50.0f * ONE_OVER_SIXTY;
		} else {
			physicsBody.velocity += target * std::clamp(
				currentSpeed * factor - limen::vector::dot(physicsBody.velocity, target),
				0.0f,
				currentSpeed * 10.0f * dt
			);
		}

		auto dot = limen::vector::dot( axes.forward, target );
		if ( !metadata.settings.strafe && metadata.walking && dot < 1.0f ) {
			auto axis = axes.up;
			float angle = limen::vector::signedAngle( axes.forward, target, axis ) * dt * 4;

			if ( physicsBody.object ) limen::physics::applyRotation( physicsBody, axis, angle ); else
			limen::transform::rotate( transform, axis, angle );
		}
	}

	{
		TIMER( 0.0625, metadata.floored && input.jump && !metadata.noclipped ) {
			physicsBody.velocity += axes.up * metadata.settings.jump;
		}
	}
	if ( metadata.floored && input.jump && metadata.noclipped ) {
		transform.position += axes.up * metadata.settings.jump * limen::physics::time::delta * 4.0f;
	}

	// crouched while its key is held, its body following whatever it was (in noclip it stands: its key takes it down; one that went into noclip
	// crouched stood there, and was left low), and standing only where there is room for it
	if ( input.crouch && metadata.noclipped ) transform.position -= axes.up * metadata.settings.jump * limen::physics::time::delta * 4.0f;
	const bool crouch = input.crouch && !metadata.noclipped;
	if ( crouch != metadata.crouching ) {
		if ( !physicsBody.object || physicsBody.collider.type != pod::ShapeType::CAPSULE ) { metadata.crouching = crouch; metadata.deltaCrouch = true; }
		else if ( ( crouch || metadata.noclipped || ::roomToStand( physicsBody, metadata.settings.crouch, metadata.floored ) ) && ::crouched( physicsBody, metadata.settings.crouch, crouch ) ) {
			if ( crouch && metadata.floored ) transform.position.y -= metadata.settings.crouch;
			metadata.crouching = crouch;
			metadata.deltaCrouch = true;
		}
	}

	if ( physicsBody.object ) limen::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
	else transform.position += physicsBody.velocity * dt;
}

void limen::PlayerMovementBehavior::render(limen::Object& self) {}
void limen::PlayerMovementBehavior::destroy(limen::Object& self) {}
#undef this
// what a load would reset: crouched, on a ladder and which way it faces; noclip is its property's (`system.noclipped`), in water its body's
void limen::PlayerMovementBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	const uint8_t flags = ( crouching ? CROUCHING : 0 ) | ( climbing ? CLIMBING : 0 ) | ( climbing && settling ? SETTLING : 0 );
	if ( !flags ) return;
	writer.u8( flags );
	if ( climbing ) writer.vec3( ladder );
}
void limen::PlayerMovementBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t flags = reader.u8();
	const pod::Vector3f facing = ( flags & CLIMBING ) ? reader.vec3() : pod::Vector3f{};
	if ( !reader.ok() ) return;
	// its body crouched as it was, where the record's pose put it; none yet: standing, as the body is
	const bool crouch = flags & CROUCHING;
	if ( crouch != crouching && self.hasComponent<pod::PhysicsBody>() ) {
		auto& body = self.getComponent<pod::PhysicsBody>();
		if ( body.object && ::crouched( body, settings.crouch, crouch ) ) crouching = crouch;
	}
	climbing = flags & CLIMBING;
	settling = flags & SETTLING;
	ladder = facing;
	if ( climbing ) { mounting = 0.0f; release = 0.0f; }
	self.wake();
}
const limen::property::Table& limen::PlayerMovementBehavior::State::properties() {
	using Self = limen::PlayerMovementBehavior::State;
	static const auto table = limen::property::table<Self>( "movement", {
		LIMEN_PROPERTY( settings.move, "movement.move", "walk speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( settings.run, "movement.run", "run speed (speed key)" ).min( 0 ),
		LIMEN_PROPERTY( settings.walk, "movement.walk", "slow walk speed (walk key)" ).min( 0 ),
		LIMEN_PROPERTY( settings.rotate, "movement.rotate", "turn speed" ),
		LIMEN_PROPERTY( settings.air, "movement.air", "air control; 1 = full" ).min( 0 ),
		LIMEN_PROPERTY( settings.strafe, "movement.strafe", "strafe (else turn toward movement)" ),
		LIMEN_PROPERTY( settings.crouch, "movement.crouch", "crouch height drop, metres" ),
		LIMEN_PROPERTY( settings.stepHeight, "movement.step", "step height, metres" ).min( 0 ),
		LIMEN_PROPERTY( settings.jump, "movement.jump", "jump velocity" ),
		LIMEN_PROPERTY( settings.swim, "movement.swim", "swim speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( settings.climb, "movement.climb", "ladder climb speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( noclipped, "system.noclipped", "noclip (noclip key)" ).effects( NOCLIP ),
	} );
	return table;
}
namespace {
	// a property change reapplies noclip to its body
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::PlayerMovementBehavior::State>();
		if ( ( property.changes & limen::PlayerMovementBehavior::NOCLIP ) && self.hasComponent<pod::PhysicsBody>() ) ::noclip( self.getComponent<pod::PhysicsBody>(), metadata.noclipped );
	}
	static limen::init::Registration playerMovementProperties( []{ limen::property::bind<limen::PlayerMovementBehavior::State>( ::changed ); } );
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "State", each global overwriting the last, so there is no global, only the component
LIMEN_LUA_NATIVE( limen::PlayerMovementBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::PlayerMovementBehavior::State)
namespace {
	static limen::init::Registration nativePlayerMovementBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::PlayerMovementBehavior::State>( ext::lua::state.lua_state(), "PlayerMovementBehavior::State" )
				.field<&limen::PlayerMovementBehavior::State::walking>( "walking" )
				.field<&limen::PlayerMovementBehavior::State::running>( "running" )
				.field<&limen::PlayerMovementBehavior::State::crouching>( "crouching" )
				.field<&limen::PlayerMovementBehavior::State::floored>( "floored" )
				.field<&limen::PlayerMovementBehavior::State::noclipped>( "noclipped" )
				.field<&limen::PlayerMovementBehavior::State::deltaCrouch>( "deltaCrouch" )
				.field<&limen::PlayerMovementBehavior::State::swimming>( "swimming" )
				.field<&limen::PlayerMovementBehavior::State::climbing>( "climbing" )
				.field<&limen::PlayerMovementBehavior::State::mounting>( "mounting" )
				.done();
		} );
	} );
}
