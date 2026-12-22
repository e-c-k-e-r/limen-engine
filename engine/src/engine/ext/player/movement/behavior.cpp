#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/record/entity.h>
#include "../input/behavior.h"
#include "../camera/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/common.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// noclip: no gravity and no collisions, else a player's body
	void noclip( pod::PhysicsBody& body, bool noclipped ) {
		if ( noclipped ) uf::physics::setGravity( body, pod::Vector3f{0,0,0} );
		else uf::physics::setGravity( body );
		uf::physics::setColliderCategory( body, noclipped ? "NONE" : "PLAYER" );
		uf::physics::setColliderMask( body, noclipped ? "NONE" : "PLAYER" );
	}
	// its capsule as crouching makes it, `crouch` metres shorter with its feet where they were, or as it stands; false for a body not a capsule
	bool crouched( pod::PhysicsBody& body, float crouch, bool crouching ) {
		if ( body.collider.type != pod::ShapeType::CAPSULE ) return false;
		const float half = crouch * 0.5f / impl::getTransform( body ).scale.y; // in its body's units, which its scale makes the world's
		body.collider.capsule.up.y += crouching ? -half : half;
		body.offsetPosition.y += crouching ? half : -half;
		return true;
	}
	enum : uint8_t { CROUCHING = 1, CLIMBING = 2, SETTLING = 4 }; // its record's
}

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerMovementBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerMovementBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)

void ext::PlayerMovementBehavior::initialize(uf::Object& self) {
	auto& metadata = this->getComponent<ext::PlayerMovementBehavior::Metadata>();
	uf::description::load( self, metadata );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( metadata ); // crouched, on a ladder, in a save's player

	if ( metadata.noclipped ) ::noclip( this->getComponent<pod::PhysicsBody>(), true );
}

void ext::PlayerMovementBehavior::tick(uf::Object& self) {
	if ( !this->hasComponent<ext::PlayerInputBehavior::Metadata>() ) return;

	auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();
	auto& metadata = this->getComponent<ext::PlayerMovementBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& physicsBody = this->getComponent<pod::PhysicsBody>();

	auto& camera = this->getComponent<uf::Camera>();
	auto& cameraTransform = camera.getTransform();
	
	auto cameraAxes = uf::transform::axes( cameraTransform );
	auto axes = uf::transform::axes( transform );

	/*if ( metadata.camera.fixed ) {
		axes = uf::transform::axes( cameraTransform );
		axes.forward.y = 0;
		axes.forward = uf::vector::normalize( axes.forward );
	}
	else*/ if ( metadata.noclipped || physicsBody.gravity == pod::Vector3f{0,0,0} ){
		axes.forward.y += cameraAxes.forward.y;
		axes.forward = uf::vector::normalize( axes.forward );
	}

	// its ground carries it, a lift, a train: velocity here is relative to the ground's, added back when set
	// on last tick's ground the ground's motion carries it whole; on a new ground it keeps its own relative velocity, slowed by friction as on the floor
	const auto* on = physicsBody.object && !metadata.noclipped ? physicsBody.activity.referenceFrame : nullptr;
	const size_t onUid = on && on->object ? on->object->getUid() : 0;
	const pod::Vector3f ground = on ? uf::physics::groundVelocity( physicsBody ) : pod::Vector3f{};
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
			UF_MSG_DEBUG_IN(Scene, "{}abled noclip: {}", (state ? "En" : "Dis"), uf::vector::toString(transform.position));
		}
	}

	float currentSpeed = metadata.settings.move;
	if ( input.run ) currentSpeed = metadata.settings.run;
	else if ( input.walk ) currentSpeed = metadata.settings.walk;

	currentSpeed *= input.magnitude;

	float currentFriction = this->getComponent<uf::ObjectBehavior::Metadata>().physics.friction; // its body's floor friction
	if ( metadata.noclipped ) currentSpeed *= 1.5f;
	if ( !metadata.floored || metadata.noclipped ) currentFriction = 1.0f;
	if ( metadata.noclipped ) physicsBody.velocity = {};

	pod::Vector3f target = (axes.forward * input.movement.y) + (axes.right * input.movement.x);
	if (uf::vector::norm(target) > 0) {
		target = uf::vector::normalize(target);
	}

	// in water: over half under a surface moves where it looks like a swimmer, jump and crouch are up and down
	// the step holds it up and slows it
	metadata.swimming = !metadata.noclipped && physicsBody.water.kind == pod::Medium::WATER && physicsBody.water.submerged >= 0.55f;
	if ( metadata.swimming ) {
		metadata.climbing = false;
		pod::Vector3f lookForward = axes.forward; lookForward.y += cameraAxes.forward.y;
		if ( uf::vector::norm(lookForward) > 0 ) lookForward = uf::vector::normalize(lookForward);
		pod::Vector3f swim = (lookForward * input.movement.y) + (axes.right * input.movement.x);
		if ( input.jump ) swim += pod::Vector3f{ 0, 1, 0 };
		if ( input.crouch ) swim -= pod::Vector3f{ 0, 1, 0 };
		if ( uf::vector::norm(swim) > 0 ) swim = uf::vector::normalize(swim);
		const float speed = metadata.settings.swim * ( input.run ? 1.5f : 1.0f );
		physicsBody.velocity += swim * std::clamp( speed - uf::vector::dot(physicsBody.velocity, swim), 0.0f, speed * 10.0f * ONE_OVER_SIXTY );
		if ( input.jump && physicsBody.water.depth < 0.35f ) physicsBody.velocity.y = std::max( physicsBody.velocity.y, metadata.settings.swim * 1.8f );
		metadata.walking = input.movement.x != 0 || input.movement.y != 0;
		metadata.running = input.run;
		if ( physicsBody.object ) uf::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
		else transform.position += physicsBody.velocity * ONE_OVER_SIXTY;
		return;
	}

	// ladders are taken by `use` or walking at them, as in Source: toward the face goes up
	pod::Vector3f lookFlat = axes.forward; lookFlat.y = 0;
	if ( uf::vector::norm(lookFlat) > 0 ) lookFlat = uf::vector::normalize(lookFlat);
	pod::Vector3f wish = target; wish.y = 0; // walk direction
	const bool wishing = uf::vector::norm(wish) > 0.5f;
	if ( wishing ) wish = uf::vector::normalize(wish);
	metadata.release = std::max( 0.0f, metadata.release - ONE_OVER_SIXTY );

	// where the body holds a ladder: its side, a body width from the ends, shoulder height at the top
	auto takeHold = [&]( const pod::Medium& ladder, const pod::Vector3f& heading ) {
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		const pod::Vector3f centre = ( ladder.min + ladder.max ) * 0.5f, size = ladder.max - ladder.min;
		const float across = uf::vector::dot( at - centre, ladder.normal );
		const float side = std::abs( across ) > 0.05f ? ( across > 0.0f ? 1.0f : -1.0f ) : ( uf::vector::dot( heading, ladder.normal ) <= 0.0f ? 1.0f : -1.0f );
		const pod::Vector3f face = ladder.normal * side;
		pod::Vector3f along = uf::vector::cross( pod::Vector3f{ 0, 1, 0 }, face );
		if ( uf::vector::norm(along) > 0 ) along = uf::vector::normalize(along);
		const float thickness = std::abs( ladder.normal.x ) * size.x + std::abs( ladder.normal.z ) * size.z, length = std::abs( along.x ) * size.x + std::abs( along.z ) * size.z;
		const float room = std::max( 0.0f, 0.5f * length - 0.35f );
		const float s = std::clamp( uf::vector::dot( at - centre, along ), -room, room );
		const float feetBelow = at.y - physicsBody.bounds.min.y;
		const float feet = std::clamp( at.y - feetBelow, ladder.min.y + 0.1f, std::max( ladder.min.y + 0.1f, ladder.max.y - 0.9f ) );
		metadata.mountAt = centre + face * ( 0.5f * thickness + 0.15f ) + along * s;
		metadata.mountAt.y = feet + feetBelow;
		metadata.mountOther = centre - face * ( 0.5f * thickness + 0.15f ) + along * s;
		metadata.mountOther.y = metadata.mountAt.y;
		metadata.mounting = 0.8f;
	};

	// `use` takes hold of a ladder in reach, walking onto the top of one holds it without climbing
	const bool usePressed = input.use && !metadata.useHeld;
	metadata.useHeld = input.use;
	if ( metadata.noclipped || input.jump ) metadata.mounting = 0.0f;
	if ( usePressed && !metadata.noclipped ) {
		pod::Medium ladder;
		if ( metadata.climbing ) {
			metadata.climbing = false;
			metadata.release = 0.5f;
		} else if ( metadata.mounting <= 0.0f && uf::physics::findLadder( physicsBody, 1.5f, ladder ) ) {
			takeHold( ladder, lookFlat );
		}
	} else if ( wishing && !metadata.noclipped && !metadata.climbing && metadata.mounting <= 0.0f && metadata.release <= 0.0f ) {
		pod::Medium ladder;
		if ( uf::physics::findLadder( physicsBody, 0.12f, ladder ) ) {
			const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
			const float feet = physicsBody.bounds.min.y;
			if ( feet >= 0.5f * ( ladder.min.y + ladder.max.y ) && feet <= ladder.max.y + 0.3f ) {
				pod::Vector3f to = { std::clamp( at.x, ladder.min.x, ladder.max.x ) - at.x, 0.0f, std::clamp( at.z, ladder.min.z, ladder.max.z ) - at.z };
				const bool toward = uf::vector::norm(to) > 0.01f ? uf::vector::dot( wish, uf::vector::normalize(to) ) > 0.6f : std::abs( uf::vector::dot( wish, ladder.normal ) ) > 0.35f;
				if ( toward ) takeHold( ladder, wish );
			}
		}
	}
	if ( metadata.mounting > 0.0f && !metadata.climbing ) {
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		if ( physicsBody.ladder.kind == pod::Medium::CLIMB && physicsBody.ladder.submerged >= 0.15f ) {
			// at the ladder: the climb below holds it on, one walking at it doesn't climb until let go
			metadata.climbing = true;
			metadata.settling = true;
			metadata.mounting = 0.0f;
		} else {
			metadata.mounting -= ONE_OVER_SIXTY;
			const pod::Vector3f to = ( metadata.mounting < 0.4f ? metadata.mountOther : metadata.mountAt ) - at;
			const pod::Vector3f across = { to.x, 0.0f, to.z };
			const float distance = uf::vector::norm( across ), fall = physicsBody.velocity.y;
			physicsBody.velocity = distance > 0.02f ? uf::vector::normalize( across ) * std::min( 4.0f, distance * 12.0f ) : pod::Vector3f{};
			physicsBody.velocity.y = distance > 0.15f ? fall : std::clamp( to.y * 12.0f, -4.0f, 4.0f );
			metadata.walking = false;
			if ( physicsBody.object ) uf::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
			else transform.position += physicsBody.velocity * ONE_OVER_SIXTY;
			return;
		}
	}

	// on a ladder: climbed from the side the body is on
	const bool atLadder = !metadata.noclipped && physicsBody.ladder.kind == pod::Medium::CLIMB;
	if ( atLadder ) {
		// `face`: which way the ladder looks, toward the climber
		const pod::Vector3f at = physicsBody.transform ? physicsBody.transform->position : transform.position;
		const float across = uf::vector::dot( at - physicsBody.ladder.centre, physicsBody.ladder.normal );
		const float side = std::abs( across ) > 0.05f ? ( across > 0.0f ? 1.0f : -1.0f ) : ( uf::vector::dot( wishing ? wish : lookFlat, physicsBody.ladder.normal ) <= 0.0f ? 1.0f : -1.0f );
		const pod::Vector3f face = physicsBody.ladder.normal * side;
		const bool toward = wishing && uf::vector::dot( wish, -face ) > 0.35f;
		if ( metadata.settling && !toward ) metadata.settling = false;
		// look is the camera's pitch on the body's facing, the part toward the face is turned up the face
		const float pitch = std::clamp( cameraAxes.forward.y, -1.0f, 1.0f );
		pod::Vector3f look = lookFlat * std::sqrt( std::max( 0.0f, 1.0f - pitch * pitch ) ); look.y = pitch;
		const pod::Vector3f moved = ( look * input.movement.y + axes.right * input.movement.x ) * metadata.settings.climb;
		const float into = uf::vector::dot( moved, face );
		const pod::Vector3f climb = metadata.settling ? pod::Vector3f{} : moved - face * into + pod::Vector3f{ 0, -into, 0 };
		const bool grounded = physicsBody.activity.grounded;
		if ( !metadata.climbing && toward && metadata.release <= 0.0f && physicsBody.ladder.submerged >= 0.15f && !( grounded && climb.y <= 0.0f ) ) metadata.climbing = true;
		if ( metadata.climbing ) {
			metadata.ladder = face;
			if ( input.jump ) {
				metadata.climbing = false;
				metadata.release = 0.5f;
				physicsBody.velocity = metadata.ladder * metadata.settings.climb * 1.5f + pod::Vector3f{ 0, 2, 0 };
			} else if ( grounded && climb.y <= 0.0f ) {
				metadata.climbing = false;
			} else {
				// steps add gravity to the velocity set here every tick, so give half back to hold the mean; it slid at 0.08 m/s without
				const pod::Vector3f g = uf::physics::getGravity( physicsBody );
				physicsBody.velocity = climb + pod::Vector3f{ 0, uf::vector::isValid( g ) ? -g.y * uf::physics::time::delta * 0.5f : 0.0f, 0 } - metadata.ladder * 0.3f;
			}
			if ( metadata.climbing || input.jump ) {
				metadata.walking = false;
				if ( physicsBody.object ) uf::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
				else transform.position += physicsBody.velocity * ONE_OVER_SIXTY;
				return;
			}
		}
	} else if ( metadata.climbing ) {
		metadata.climbing = false;
		metadata.release = 0.6f;
		if ( physicsBody.velocity.y > 0.1f ) physicsBody.velocity = -metadata.ladder * metadata.settings.climb * 0.8f + pod::Vector3f{ 0, 1.5f, 0 };
	}

	physicsBody.velocity *= { currentFriction, 1.0f, currentFriction };

	metadata.walking = (input.movement.x != 0 || input.movement.y != 0);
	metadata.running = input.run;

	if ( metadata.walking && !metadata.noclipped && physicsBody.object ) {
		float stepHeight = metadata.settings.stepHeight;
		float lookAhead = 0.15f;

		// its capsule as big as its scale makes it (pod::Collider)
		const auto scale = impl::getTransform( physicsBody ).scale;
		float radius = 0.5f;
		float cylHalfHeight = 1.0f;
		if ( physicsBody.collider.type == pod::ShapeType::CAPSULE ) {
			radius = impl::radiusOf( physicsBody );
			cylHalfHeight = uf::vector::norm(physicsBody.collider.capsule.up * scale);
		}

		pod::Vector3f centerPos = transform.position + physicsBody.offsetPosition * scale;
		float feetY = centerPos.y - (cylHalfHeight + radius);

		pod::Vector3f checkDir = target;
		checkDir.y = 0;
		if ( uf::vector::norm(checkDir) > 0.0f ) {
			checkDir = uf::vector::normalize(checkDir);
		}

		bool steppedThisFrame = false;

		if ( uf::vector::norm(checkDir) > 0.0f ) {
			pod::Ray highFwdRay;
			highFwdRay.origin = centerPos;
			highFwdRay.origin.y = feetY + stepHeight + 0.1f;
			highFwdRay.direction = checkDir;

			auto highFwdHit = uf::physics::rayCast( highFwdRay, physicsBody, radius + lookAhead + 0.1f );

			if ( highFwdHit.contact.penetration > (radius + lookAhead) ) {
				pod::Ray downRay;
				downRay.origin = centerPos + (checkDir * (radius + lookAhead));
				downRay.origin.y = feetY + stepHeight + 0.1f;
				downRay.direction = -axes.up;

				auto downHit = uf::physics::rayCast( downRay, physicsBody, stepHeight * 1.5f );

				if ( downHit.contact.penetration <= stepHeight * 1.5f ) {
					float floorDot = uf::vector::dot(downHit.contact.normal, axes.up);
					float stairYDifference = downHit.contact.point.y - feetY;

					if ( floorDot > uf::physics::settings.groundedThreshold ) {
						if ( stairYDifference > 0.05f && stairYDifference <= stepHeight ) {
							transform.position.y += stairYDifference;

							if ( this->hasComponent<ext::PlayerCameraBehavior::Metadata>() ) {
								this->getComponent<ext::PlayerCameraBehavior::Metadata>().stairOffset -= stairYDifference;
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
				auto stickHit = uf::physics::rayCast( stickRay, physicsBody, castDist );

				if ( stickHit.contact.penetration > 0.0f && stickHit.contact.penetration <= castDist ) {
					float floorDot = uf::vector::dot(stickHit.contact.normal, axes.up);
					float floorY = stickHit.contact.point.y;
					float dropDist = feetY - floorY;

					if ( floorDot > uf::physics::settings.groundedThreshold ) {

						if ( dropDist > 0.01f && dropDist <= stepHeight ) {
							bool shouldSnapDown = true;

							if ( uf::vector::norm(checkDir) > 0.0f ) {
								pod::Ray fwdDownRay;
								fwdDownRay.origin = centerPos + (checkDir * (radius + 0.1f));
								fwdDownRay.origin.y = feetY + stepHeight + 0.1f;
								fwdDownRay.direction = -axes.up;

								float fwdCastDist = stepHeight * 1.5f;
								auto fwdHit = uf::physics::rayCast(fwdDownRay, physicsBody, fwdCastDist);

								if ( fwdHit.contact.penetration > 0.0f && fwdHit.contact.penetration <= fwdCastDist ) {
									float fwdDropDist = feetY - fwdHit.contact.point.y;

									if ( fwdDropDist >= -0.25f && fwdDropDist <= 0.05f ) {
										shouldSnapDown = false;
									}
								}
							}

							if ( shouldSnapDown ) {
								float hSpeed = uf::vector::norm(pod::Vector3f{physicsBody.velocity.x, 0.0f, physicsBody.velocity.z});
								if ( hSpeed < 1.0f ) hSpeed = currentSpeed;
								physicsBody.velocity.y = -hSpeed * 1.5f;

								if ( uf::vector::norm(target) > 0.0f ) {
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

	if ( metadata.walking ) {
		float factor = metadata.floored ? 1.0f : metadata.settings.air;
		if ( metadata.noclipped ) {
			physicsBody.velocity += target * currentSpeed * 50.0f * ONE_OVER_SIXTY;
		} else {
			physicsBody.velocity += target * std::clamp(
				currentSpeed * factor - uf::vector::dot(physicsBody.velocity, target),
				0.0f,
				currentSpeed * 10.0f * ONE_OVER_SIXTY
			);
		}

		auto dot = uf::vector::dot( axes.forward, target );
		if ( !metadata.settings.strafe && dot < 1.0f ) {
			auto axis = axes.up;
			float angle = uf::vector::signedAngle( axes.forward, target, axis ) * ONE_OVER_SIXTY /*uf::physics::time::delta*/ * 4;

			if ( physicsBody.object ) uf::physics::applyRotation( physicsBody, axis, angle ); else
			uf::transform::rotate( transform, axis, angle );
		}
	}

	{
		TIMER( 0.0625, metadata.floored && input.jump && !metadata.noclipped ) {
			physicsBody.velocity += axes.up * metadata.settings.jump;
		}
	}
	if ( metadata.floored && input.jump && metadata.noclipped ) {
		transform.position += axes.up * metadata.settings.jump * uf::physics::time::delta * 4.0f;
	}

	if ( input.crouch ) {
		if ( metadata.noclipped ) transform.position -= axes.up * metadata.settings.jump * uf::physics::time::delta * 4.0f;
		else {
			if ( !metadata.crouching ) metadata.deltaCrouch = true;
			metadata.crouching = true;
		}
	} else {
		if ( metadata.crouching ) metadata.deltaCrouch = true;
		metadata.crouching = false;
	}

	if ( metadata.deltaCrouch && !metadata.noclipped && physicsBody.object ) {
		if ( ::crouched( physicsBody, metadata.settings.crouch, metadata.crouching ) && metadata.crouching && metadata.floored ) transform.position.y -= metadata.settings.crouch;
	}

	if ( physicsBody.object ) uf::physics::setVelocity(physicsBody, physicsBody.velocity + ground);
	else transform.position += physicsBody.velocity * ONE_OVER_SIXTY;
}

void ext::PlayerMovementBehavior::render(uf::Object& self) {}
void ext::PlayerMovementBehavior::destroy(uf::Object& self) {}
#undef this
// what a load would reset: crouched, on a ladder and which way it faces; noclip is its property's (`system.noclipped`), in water its body's
void ext::PlayerMovementBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	const uint8_t flags = ( crouching ? CROUCHING : 0 ) | ( climbing ? CLIMBING : 0 ) | ( climbing && settling ? SETTLING : 0 );
	if ( !flags ) return;
	writer.u8( flags );
	if ( climbing ) writer.vec3( ladder );
}
void ext::PlayerMovementBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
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
const uf::property::Table& ext::PlayerMovementBehavior::Metadata::properties() {
	using Self = ext::PlayerMovementBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "movement", {
		UF_PROPERTY( settings.move, "movement.move", "walk speed, m/s" ).min( 0 ),
		UF_PROPERTY( settings.run, "movement.run", "run speed (speed key)" ).min( 0 ),
		UF_PROPERTY( settings.walk, "movement.walk", "slow walk speed (walk key)" ).min( 0 ),
		UF_PROPERTY( settings.rotate, "movement.rotate", "turn speed" ),
		UF_PROPERTY( settings.air, "movement.air", "air control; 1 = full" ).min( 0 ),
		UF_PROPERTY( settings.strafe, "movement.strafe", "strafe (else turn toward movement)" ),
		UF_PROPERTY( settings.crouch, "movement.crouch", "crouch height drop, metres" ),
		UF_PROPERTY( settings.stepHeight, "movement.step", "step height, metres" ).min( 0 ),
		UF_PROPERTY( settings.jump, "movement.jump", "jump velocity" ),
		UF_PROPERTY( settings.swim, "movement.swim", "swim speed, m/s" ).min( 0 ),
		UF_PROPERTY( settings.climb, "movement.climb", "ladder climb speed, m/s" ).min( 0 ),
		UF_PROPERTY( noclipped, "system.noclipped", "noclip (noclip key)" ).effects( NOCLIP ),
	} );
	return table;
}
namespace {
	// a property change reapplies noclip to its body
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::PlayerMovementBehavior::Metadata>();
		if ( ( property.changes & ext::PlayerMovementBehavior::NOCLIP ) && self.hasComponent<pod::PhysicsBody>() ) ::noclip( self.getComponent<pod::PhysicsBody>(), metadata.noclipped );
	}
	static uf::StaticInitialization playerMovementProperties( []{ uf::property::bind<ext::PlayerMovementBehavior::Metadata>( ::changed ); } );
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "Metadata", each global overwriting the last, so there is no global, only the component
UF_LUA_NATIVE( ext::PlayerMovementBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::PlayerMovementBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativePlayerMovementBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::PlayerMovementBehavior::Metadata>( ext::lua::state.lua_state(), "PlayerMovementBehavior::Metadata" )
				.field<&ext::PlayerMovementBehavior::Metadata::walking>( "walking" )
				.field<&ext::PlayerMovementBehavior::Metadata::running>( "running" )
				.field<&ext::PlayerMovementBehavior::Metadata::crouching>( "crouching" )
				.field<&ext::PlayerMovementBehavior::Metadata::floored>( "floored" )
				.field<&ext::PlayerMovementBehavior::Metadata::noclipped>( "noclipped" )
				.field<&ext::PlayerMovementBehavior::Metadata::deltaCrouch>( "deltaCrouch" )
				.field<&ext::PlayerMovementBehavior::Metadata::swimming>( "swimming" )
				.field<&ext::PlayerMovementBehavior::Metadata::climbing>( "climbing" )
				.field<&ext::PlayerMovementBehavior::Metadata::mounting>( "mounting" )
				.done();
		} );
	} );
}
