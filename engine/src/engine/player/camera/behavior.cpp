#include "../../volume/behavior.h"
#include <limen/utils/math/random.h>
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/settings/settings.h>
#include "../input/behavior.h"
#include "../movement/behavior.h"

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <cstdlib>
#include <cmath>
#include <limen/ext/json/json.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/window.h>
#include <limen/utils/math/math.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/audio/audio.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/physics.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/io/inputs.h>

#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/record/entity.h>

#include "../../scene/ext_behavior.h"

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// mouse settings, limen::settings block window.mouse: view turn per unit, share of the last turn kept
	struct Mouse {
		pod::Vector2f sensitivity = { 50, 50 };
		pod::Vector2f smoothing = { 0.25f, 0.25f };
		static const limen::property::Table& properties() {
			using Self = Mouse;
			static const auto table = limen::property::table<Self>( "mouse", {
				LIMEN_PROPERTY( sensitivity, "sensitivity", "mouse sensitivity [x, y]" ).effects( limen::settings::MENU ),
				LIMEN_PROPERTY( smoothing, "smoothing", "mouse smoothing [x, y]" ),
			} );
			return table;
		}
	} mouse;
	static limen::init::Registration mouseBlock( []{ limen::settings::add( "window.mouse", ::mouse ); } );

	// its camera's projection from its lens: an ortho box, or its fov over its size, 0: the window's
	void projected( limen::Object& self ) {
		const auto& lens = self.getComponent<limen::PlayerCameraBehavior::State>().lens;
		auto& camera = self.getComponent<pod::Camera>();
		if ( lens.ortho ) {
			limen::camera::projection( camera, limen::matrix::orthographic( lens.left, lens.right, lens.bottom, lens.top, lens.nearPlane, lens.farPlane ) );
		} else {
			float fov = lens.fov * (3.14159265358f / 180.0f);
			pod::Vector2f range = lens.clip;
			pod::Vector2ui size = lens.size;
			// the window's as it is: a fullscreen one's, not window.size (what it is windowed), whose shape the editor's eye and a resize take
			if ( size.x == 0 || size.y == 0 ) size = pod::Vector2ui{limen::renderer::settings::width, limen::renderer::settings::height};
			if ( size.x == 0 || size.y == 0 ) size = limen::vector::decode( limen::settings::get( "window.size" ), pod::Vector2ui{} );
			float raidou = (float) size.x / (float) size.y;
		#if LIMEN_ENV_DREAMCAST
			range.y = 32;
		#endif
		#if LIMEN_USE_OPENVR
			if ( ext::openvr::enabled ) {
				limen::camera::projection( camera, ext::openvr::hmdProjectionMatrix(0, range.x, range.y), 0 );
				limen::camera::projection( camera, ext::openvr::hmdProjectionMatrix(1, range.x, range.y), 1 );
			} else
		#endif
			{
				limen::camera::projection( camera, limen::matrix::perspective( fov, raidou, range.x, range.y ) );
			}
		}
		limen::camera::update( camera );
	}
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerCameraBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerCameraBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this (&self)

bool limen::PlayerCameraBehavior::kick( limen::Object& self, const pod::Vector3f& degrees ) {
	if ( !this->hasComponent<limen::PlayerCameraBehavior::State>() ) return false;
	this->getComponent<limen::PlayerCameraBehavior::State>().punch.velocity += degrees * 20.0f;
	return true;
}
bool limen::PlayerCameraBehavior::shake( limen::Object& self, float amplitude, float frequency, float seconds ) {
	if ( !this->hasComponent<limen::PlayerCameraBehavior::State>() ) return false;
	auto& shaking = this->getComponent<limen::PlayerCameraBehavior::State>().shaking;
	const double now = limen::time::current;
	// (one shaking harder now goes on)
	if ( shaking.start >= 0.0 && now < shaking.start + shaking.seconds ) {
		const float left = shaking.amplitude * (float) ( ( shaking.start + shaking.seconds - now ) / std::max( 1.0e-3f, shaking.seconds ) );
		if ( left > amplitude ) return true;
	}
	shaking.amplitude = std::max( 0.0f, amplitude ); shaking.frequency = std::max( 0.0f, frequency ); shaking.seconds = std::max( 0.0f, seconds );
	shaking.start = now; shaking.next = now;
	return true;
}
bool limen::PlayerCameraBehavior::lunge( limen::Object& self, float by, float out, float back ) {
	if ( !this->hasComponent<limen::PlayerCameraBehavior::State>() ) return false;
	auto& lunging = this->getComponent<limen::PlayerCameraBehavior::State>().lunging;
	lunging.by = by; lunging.out = std::max( 0.0f, out ); lunging.back = std::max( 0.0f, back );
	lunging.start = limen::time::current;
	return true;
}
void limen::PlayerCameraBehavior::initialize( limen::Object& self ) {
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<limen::PlayerCameraBehavior::State>();

	auto& camera = this->getComponent<pod::Camera>();
	auto& cameraTransform = camera.transform;

	camera.stereoscopic = true;

	limen::description::load( self, metadata );


	cameraTransform.position = metadata.eye.position;
	cameraTransform.scale = metadata.eye.scale;
	cameraTransform.orientation = metadata.eye.orientation;

	cameraTransform.reference = metadata.fixed ? NULL : &transform;

	::projected( self );

	metadata.mouse.sensitivity = ::mouse.sensitivity;
	metadata.mouse.smoothing = ::mouse.smoothing;
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( metadata ); // its look, in a save's player
	this->addHook( "settings:window.mouse.sensitivity", [&]( limen::settings::Changed& ){ self.getComponent<limen::PlayerCameraBehavior::State>().mouse.sensitivity = ::mouse.sensitivity; });
	this->addHook( "settings:window.mouse.smoothing", [&]( limen::settings::Changed& ){ self.getComponent<limen::PlayerCameraBehavior::State>().mouse.smoothing = ::mouse.smoothing; });
}

void limen::PlayerCameraBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::PlayerCameraBehavior::State>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<pod::Camera>();
	auto& cameraTransform = camera.transform;

	auto axes = limen::transform::axes(transform);

	if ( limen::renderer::states::resized && limen::renderer::settings::width > 0 && limen::renderer::settings::height > 0 ) ::projected( self );
	// dead: the eye is its death's (PlayerLifeBehavior), not the mouse's
	if ( this->hasComponent<limen::HealthBehavior::State>() && this->getComponent<limen::HealthBehavior::State>().run.dead ) return;

	// a portal turned the body past what it shows (it keeps its up): the eye takes the rest, its turn about up given to the body (what walks where it
	// looks), its roll kept apart and eased back to level
	if ( this->hasComponent<pod::PhysicsBody>() ) {
		auto& body = this->getComponent<pod::PhysicsBody>();
		const auto turn = body.portalTurn;
		if ( std::fabs( turn.w ) < 1.0f - 1.0e-6f ) {
			body.portalTurn = { 0, 0, 0, 1 };
			const auto now = limen::quaternion::multiply( turn, limen::quaternion::multiply( cameraTransform.orientation, limen::quaternion::inverse( metadata.applied ) ) );
			const auto ahead = limen::quaternion::rotate( now, pod::Vector3f{ 0, 0, 1 } ), across = limen::quaternion::rotate( now, pod::Vector3f{ 1, 0, 0 } ), above = limen::quaternion::rotate( now, pod::Vector3f{ 0, 1, 0 } );
			// (straight up or down its turn about up and its roll are one: all of it the turn)
			const bool level = std::fabs( ahead.y ) < 0.999f;
			const float yaw = level ? std::atan2( ahead.x, ahead.z ) : std::atan2( -across.z, across.x );
			const float pitch = std::asin( std::clamp( -ahead.y, -1.0f, 1.0f ) );
			const float roll = level ? std::atan2( across.y, above.y ) : 0.0f;
			if ( body.object ) limen::physics::applyRotation( body, pod::Vector3f{ 0, 1, 0 }, yaw );
			else limen::transform::rotate( transform, pod::Vector3f{ 0, 1, 0 }, yaw );
			metadata.portal.roll = std::remainder( metadata.portal.roll + roll, 6.2831853f );
			metadata.portal.rate = 0.0f;
			cameraTransform.orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, pitch ), metadata.applied );
		}
	}
	// level again: Portal 1's rate, up to 120 degrees a second (twice that on the ground), gaining 400 a second
	if ( metadata.portal.roll != 0.0f ) {
		const float dt = std::min( limen::time::delta, 0.1f );
		const bool floored = this->hasComponent<limen::PlayerMovementBehavior::State>() && this->getComponent<limen::PlayerMovementBehavior::State>().floored;
		metadata.portal.rate = std::min( metadata.portal.rate + 400.0f * dt, floored ? 240.0f : 120.0f );
		const float step = metadata.portal.rate * dt * 3.14159265f / 180.0f;
		metadata.portal.roll = std::fabs( metadata.portal.roll ) <= step ? 0.0f : metadata.portal.roll - std::copysign( step, metadata.portal.roll );
	}

	// the eye is made whole each tick: its turn (its orientation without last tick's kick and roll: what else turned it, a script, a save, is kept),
	// then the kick and the roll about its own axes. Turned a little at a time about axes that move, a roll came back short of level and stayed
	const auto base = limen::quaternion::multiply( cameraTransform.orientation, limen::quaternion::inverse( metadata.applied ) );
	const auto ahead = limen::quaternion::rotate( base, pod::Vector3f{ 0, 0, 1 } ), across = limen::quaternion::rotate( base, pod::Vector3f{ 1, 0, 0 } );
	const float yaw = std::atan2( -across.z, across.x ); // (none but a script's: the body turns about up; by its right, which a pitch leaves level, so looking straight up or down does not lose it)
	float pitch = std::atan2( -ahead.y, limen::vector::dot( ahead, pod::Vector3f{ -across.z, 0, across.x } ) ); // (a turn about +x looks down)

	if ( this->hasComponent<limen::PlayerInputBehavior::State>() ) {
		auto& input = this->getComponent<limen::PlayerInputBehavior::State>();

		if ( input.lookTaken && ( input.look.x != 0 || input.look.y != 0 ) ) { input.taken += input.look; input.look = {0, 0}; } // (a script's, not the eye's)
		if ( input.look.x != 0 || input.look.y != 0 ) { // either: a purely horizontal look has no y
			metadata.queued.x += input.look.x * metadata.mouse.sensitivity.x;
			metadata.queued.y += input.look.y * metadata.mouse.sensitivity.y;

			// Note: ensure you reset input.look = {0,0} at the start of PlayerInputBehavior::tick!
			input.look = {0, 0};
		}

		if ( metadata.queued.x != 0 || metadata.queued.y != 0 ) {
			auto lookDelta = metadata.queued;
			metadata.queued -= lookDelta * metadata.mouse.smoothing;

			if ( lookDelta.x != 0 ) {
				if ( metadata.invert.x ) lookDelta.x *= -1;
				metadata.limit.current.x += lookDelta.x;

				if ( limen::math::isNaN( metadata.limit.current.x ) || (metadata.limit.current.x < metadata.limit.max.x && metadata.limit.current.x > metadata.limit.min.x) ) {
					if ( this->hasComponent<pod::PhysicsBody>() ) {
						auto& physicsBody = this->getComponent<pod::PhysicsBody>();
						if ( physicsBody.object ) limen::physics::applyRotation( physicsBody, axes.up, lookDelta.x );
						else limen::transform::rotate( transform, axes.up, lookDelta.x );
					} else {
						limen::transform::rotate(transform, axes.up, lookDelta.x);
					}
				} else metadata.limit.current.x -= lookDelta.x;
			}

			if ( lookDelta.y != 0 ) pitch += metadata.invert.y ? -lookDelta.y : lookDelta.y;
		}
	}
	// never past straight up or down, nor its limits where it has them
	{
		const float half = 1.5707963f - 1.0e-3f; // (a hair short of straight: what goes ahead along the ground still has a way)
		const float lo = limen::math::isNaN( metadata.limit.min.y ) ? -half : std::max( -half, metadata.limit.min.y );
		const float hi = limen::math::isNaN( metadata.limit.max.y ) ? half : std::min( half, metadata.limit.max.y );
		pitch = std::clamp( pitch, lo, std::max( lo, hi ) );
		metadata.limit.current.y = pitch;
	}

	// a kick: Source's DecayPunchAngle (damping 9, a spring of 65), turned by what changed of it since the last tick
	{
		auto& punch = metadata.punch;
		const float dt = std::min( limen::time::delta, 0.1f );
		if ( limen::vector::dot( punch.angle, punch.angle ) > 1.0e-6f || limen::vector::dot( punch.velocity, punch.velocity ) > 1.0e-6f ) {
			punch.angle += punch.velocity * dt;
			punch.velocity *= std::max( 0.0f, 1.0f - 9.0f * dt );
			punch.velocity -= punch.angle * std::clamp( 65.0f * dt, 0.0f, 2.0f );
			punch.angle = { std::clamp( punch.angle.x, -89.0f, 89.0f ), std::clamp( punch.angle.y, -179.0f, 179.0f ), std::clamp( punch.angle.z, -89.0f, 89.0f ) };
		} else punch.angle = punch.velocity = {};
	}

	if ( metadata.fixed ) {
		cameraTransform.reference = NULL;
		cameraTransform.position = transform.position + metadata.offset;
	} else {
		if ( metadata.offset != pod::Vector3f{0,0,0} ) {
			metadata.intermediary.position = limen::quaternion::rotate( transform.orientation, metadata.offset );
			metadata.intermediary.reference = &transform;
			cameraTransform.reference = &metadata.intermediary;
		}
		if ( this->hasComponent<limen::PlayerInputBehavior::State>() && this->hasComponent<limen::PlayerMovementBehavior::State>() ) {
			auto& input = this->getComponent<limen::PlayerInputBehavior::State>();
			auto& movement = this->getComponent<limen::PlayerMovementBehavior::State>();

			float targetRoll = -input.movement.x * metadata.bob.roll;
			metadata.viewRoll = std::lerp(metadata.viewRoll, targetRoll, 8.0f * ONE_OVER_SIXTY);

			if ( this->hasComponent<pod::PhysicsBody>() ) {
				auto& physicsBody = this->getComponent<pod::PhysicsBody>();
				float currentYVel = physicsBody.velocity.y;

				if ( movement.floored && !metadata.wasFloored ) {
					if ( metadata.lastYVelocity < -4.0f ) {
						metadata.punchVelocity += metadata.lastYVelocity * 0.025f;
					}
				}

				metadata.punchVelocity += (0.0f - metadata.viewPunch) * 0.2f;
				metadata.punchVelocity *= 0.7f;
				metadata.viewPunch += metadata.punchVelocity;

				metadata.viewPunch = std::clamp(metadata.viewPunch, -0.5f, 0.0f);

				float punchDelta = metadata.viewPunch - metadata.previousPunch;
				metadata.previousPunch = metadata.viewPunch;

				float lerpSpeed = (metadata.stairOffset > 0.0f) ? 5.0f : 15.0f;
				metadata.stairOffset = std::lerp(metadata.stairOffset, 0.0f, lerpSpeed * ONE_OVER_SIXTY);

				if ( std::abs(metadata.stairOffset) < 0.0001f ) metadata.stairOffset = 0.0f;

				float stairDelta = metadata.stairOffset - metadata.previousStairOffset;
				metadata.previousStairOffset = metadata.stairOffset;

				cameraTransform.position.y += punchDelta + stairDelta;

				metadata.wasFloored = movement.floored;
				metadata.lastYVelocity = currentYVel;
			}
		}
	}

	// a shake: a new aim each 1/frequency seconds within what is left of it, swung toward by a sine that quickens as it dies (Source's CalcShake);
	// what moved the camera last tick taken back first
	{
		auto& shaking = metadata.shaking;
		if ( !metadata.fixed ) cameraTransform.position -= shaking.applied; // (a fixed camera is put where it is each tick)
		shaking.applied = {}; shaking.roll = 0.0f;
		const double now = limen::time::current;
		if ( shaking.start >= 0.0 && now < shaking.start + shaking.seconds && shaking.amplitude > 0.0f ) {
			if ( now >= shaking.next ) {
				shaking.next = now + ( shaking.frequency > 0.0f ? 1.0 / shaking.frequency : 1.0e9 );
				const auto random = [&]( float most ) { return limen::random::between( -1.0f, 1.0f ) * most; };
				shaking.aim = { random( shaking.amplitude ), random( shaking.amplitude ), random( shaking.amplitude ) };
				shaking.aimRoll = random( shaking.amplitude * 0.25f );
			}
			const float fraction = (float) ( ( shaking.start + shaking.seconds - now ) / std::max( 1.0e-3f, shaking.seconds ) );
			const float quicker = fraction > 0.0f ? shaking.frequency / fraction : 0.0f;
			const float swing = fraction * fraction * std::sin( (float) std::fmod( now * quicker, 6283.18530718 ) );
			shaking.applied = shaking.aim * swing;
			shaking.roll = shaking.aimRoll * swing;
			cameraTransform.position += shaking.applied;
		} else shaking.start = -1.0;
	}
	// a lunge: ahead, level, then back, each frame the rest of the way by the share of its time gone (Dark's cPlayerMotion::Update at 60 a second:
	// most of the way in half its time); what moved the camera last tick taken back first
	{
		auto& lunging = metadata.lunging;
		if ( !metadata.fixed ) cameraTransform.position -= lunging.applied;
		lunging.applied = {};
		if ( lunging.start >= 0.0 ) {
			const float t = (float) ( limen::time::current - lunging.start );
			const auto eased = []( float t, float seconds ) { return 1.0f - std::exp( -30.0f * t * t / std::max( 1.0e-3f, seconds ) ); };
			float share = 0.0f;
			if ( t < lunging.out ) share = eased( t, lunging.out );
			else if ( t < lunging.out + lunging.back ) share = eased( lunging.out, lunging.out ) * ( 1.0f - eased( t - lunging.out, lunging.back ) );
			else lunging.start = -1.0;
			lunging.applied = limen::quaternion::rotate( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, yaw ), pod::Vector3f{ 0, 0, lunging.by * share } );
			cameraTransform.position += lunging.applied;
		}
	}

	// its head's bob: a dip and a sway at each step's middle, the sway to each side in turn, as much of it as it is walking on the ground
	{
		auto& bob = metadata.bob;
		if ( !metadata.fixed ) cameraTransform.position -= bob.applied;
		bob.applied = {};
		if ( ( bob.down != 0.0f || bob.side != 0.0f ) && this->hasComponent<limen::PlayerMovementBehavior::State>() ) {
			const auto& movement = this->getComponent<limen::PlayerMovementBehavior::State>();
			const float dt = std::min( limen::time::delta, 0.1f );
			const bool stepping = movement.walking && movement.floored && !movement.noclipped && !movement.climbing && !movement.swimming && !movement.stepDue;
			bob.weight = std::clamp( bob.weight + ( stepping ? 1.0f : -1.0f ) * dt * 6.0f, 0.0f, 1.0f );
			const float rise = std::sin( 3.14159265358f * std::clamp( movement.stepPhase, 0.0f, 1.0f ) ) * bob.weight;
			bob.applied = pod::Vector3f{ ( movement.stepsTaken & 1u ) ? bob.side : -bob.side, -bob.down, 0.0f } * rise;
			if ( !metadata.fixed ) cameraTransform.position += bob.applied;
		} else bob.weight = 0.0f;
	}

	// (the kick: up is against a turn about +x, right with one about +y)
	{
		const auto& punch = metadata.punch;
		const float rad = 3.14159265358f / 180.0f;
		metadata.applied = limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, -punch.angle.x * rad ), limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, punch.angle.y * rad ) ), limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, metadata.viewRoll + ( punch.angle.z + metadata.shaking.roll ) * rad + metadata.portal.roll ) );
		cameraTransform.orientation = limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, yaw ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, pitch ) ), metadata.applied );
	}

	limen::camera::update( camera );
}

void limen::PlayerCameraBehavior::render( limen::Object& self ) {}
void limen::PlayerCameraBehavior::destroy( limen::Object& self ) {}
#undef this
void limen::PlayerCameraBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !self.hasComponent<pod::Camera>() ) return;
	writer.quat( self.getComponent<pod::Camera>().transform.orientation );
	writer.vec3( limit.current );
}
void limen::PlayerCameraBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const auto orientation = reader.quat();
	const auto current = reader.vec3();
	if ( !reader.ok() || !self.hasComponent<pod::Camera>() ) return;
	self.getComponent<pod::Camera>().transform.orientation = orientation;
	limit.current = current;
	queued = {}; // (a look still to come is not the saved one's)
}
const limen::property::Table& limen::PlayerCameraBehavior::State::properties() {
	using Self = limen::PlayerCameraBehavior::State;
	static const auto table = limen::property::table<Self>( "camera", {
		LIMEN_PROPERTY( eye.position, "camera.position", "camera position" ).effects( EYE ),
		LIMEN_PROPERTY( eye.scale, "camera.scale", "camera scale" ).effects( EYE ),
		LIMEN_PROPERTY( eye.orientation, "camera.orientation", "initial camera orientation" ),
		LIMEN_PROPERTY( offset, "camera.offset", "camera offset, rotated with it" ),
		LIMEN_PROPERTY( fixed, "camera.settings.fixed", "camera does not rotate with it" ).effects( EYE ),
		LIMEN_PROPERTY( invert, "camera.invert", "invert look, per axis" ),
		LIMEN_PROPERTY( limit.min, "camera.limit.minima", "min turn per axis, radians; null = none (it never looks past straight up or down)" ),
		LIMEN_PROPERTY( limit.max, "camera.limit.maxima", "max turn per axis; null = none" ),
		LIMEN_PROPERTY( limit.current, "camera.limit.current", "current turn; null = unlimited" ),
		LIMEN_PROPERTY( lens.fov, "camera.settings.fov", "field of view, degrees" ).range( 1, 179 ).effects( LENS ),
		LIMEN_PROPERTY( lens.clip, "camera.settings.clip", "near and far planes, metres" ).effects( LENS ),
		LIMEN_PROPERTY( lens.size, "camera.settings.size", "aspect size; none = window's" ).effects( LENS ),
		LIMEN_PROPERTY( lens.ortho, "camera.ortho", "orthographic" ).effects( LENS ),
		LIMEN_PROPERTY( lens.left, "camera.settings.left", "ortho left" ).effects( LENS ),
		LIMEN_PROPERTY( lens.right, "camera.settings.right", "ortho right" ).effects( LENS ),
		LIMEN_PROPERTY( lens.bottom, "camera.settings.bottom", "ortho bottom" ).effects( LENS ),
		LIMEN_PROPERTY( lens.top, "camera.settings.top", "ortho top" ).effects( LENS ),
		LIMEN_PROPERTY( lens.nearPlane, "camera.settings.near", "ortho near plane" ).effects( LENS ),
		LIMEN_PROPERTY( lens.farPlane, "camera.settings.far", "ortho far plane" ).effects( LENS ),
		LIMEN_PROPERTY( bob.down, "camera.bob.down", "its head's dip at each step's middle, metres (Dark's footfalls)" ),
		LIMEN_PROPERTY( bob.side, "camera.bob.side", "its head's sway at each step's middle, to each side in turn, metres" ),
		LIMEN_PROPERTY( bob.roll, "camera.bob.roll", "its roll as it strafes, radians at a full strafe" ),
	} );
	return table;
}
namespace {
	// a property change: its camera's projection, its camera's mount
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::PlayerCameraBehavior::State>();
		if ( !self.hasComponent<pod::Camera>() ) return;
		if ( property.changes & limen::PlayerCameraBehavior::EYE ) {
			auto& cameraTransform = self.getComponent<pod::Camera>().transform;
			cameraTransform.position = metadata.eye.position;
			cameraTransform.scale = metadata.eye.scale;
			cameraTransform.reference = metadata.fixed ? NULL : &self.getComponent<pod::Transform<>>();
		}
		if ( property.changes & limen::PlayerCameraBehavior::LENS ) ::projected( self.as<limen::Object>() );
	}
	static limen::init::Registration playerCameraProperties( []{ limen::property::bind<limen::PlayerCameraBehavior::State>( ::changed ); } );
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "State", each global overwriting the last, so there is no global, only the component
LIMEN_LUA_NATIVE( limen::PlayerCameraBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::PlayerCameraBehavior::State)
namespace {
	static limen::init::Registration nativePlayerCameraBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::PlayerCameraBehavior::State>( ext::lua::state.lua_state(), "PlayerCameraBehavior::State" )
				.field<&limen::PlayerCameraBehavior::State::fixed>( "fixed" )
				.field<&limen::PlayerCameraBehavior::State::offset>( "offset" )
				.field<&limen::PlayerCameraBehavior::State::viewRoll>( "viewRoll" )
				.field<&limen::PlayerCameraBehavior::State::viewPunch>( "viewPunch" )
				.field<&limen::PlayerCameraBehavior::State::punchVelocity>( "punchVelocity" )
				.field<&limen::PlayerCameraBehavior::State::lastYVelocity>( "lastYVelocity" )
				.field<&limen::PlayerCameraBehavior::State::wasFloored>( "wasFloored" )
				.field<&limen::PlayerCameraBehavior::State::stairOffset>( "stairOffset" )
				.done();
		} );
	} );
}
