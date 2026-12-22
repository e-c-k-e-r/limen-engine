#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/settings/settings.h>
#include "../input/behavior.h"
#include "../movement/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/audio/audio.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/io/inputs.h>

#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include <uf/engine/record/entity.h>

#include "../../scene/behavior.h"

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// mouse settings, uf::settings block window.mouse: view turn per unit, share of the last turn kept
	struct Mouse {
		pod::Vector2f sensitivity = { 50, 50 };
		pod::Vector2f smoothing = { 0.25f, 0.25f };
		static const uf::property::Table& properties() {
			using Self = Mouse;
			static const auto table = uf::property::table<Self>( "mouse", {
				UF_PROPERTY( sensitivity, "sensitivity", "mouse sensitivity [x, y]" ).effects( uf::settings::MENU ),
				UF_PROPERTY( smoothing, "smoothing", "mouse smoothing [x, y]" ),
			} );
			return table;
		}
	} mouse;
	static uf::StaticInitialization mouseBlock( []{ uf::settings::add( "window.mouse", ::mouse ); } );

	// its camera's projection from its lens: an ortho box, or its fov over its size, 0: the window's
	void projected( uf::Object& self ) {
		const auto& lens = self.getComponent<ext::PlayerCameraBehavior::Metadata>().lens;
		auto& camera = self.getComponent<pod::Camera>();
		if ( lens.ortho ) {
			uf::camera::projection( camera, uf::matrix::orthographic( lens.left, lens.right, lens.bottom, lens.top, lens.nearPlane, lens.farPlane ) );
		} else {
			float fov = lens.fov * (3.14159265358f / 180.0f);
			pod::Vector2f range = lens.clip;
			pod::Vector2ui size = lens.size;
			if ( size.x == 0 || size.y == 0 ) size = uf::vector::decode( uf::settings::get( "window.size" ), pod::Vector2ui{} );
			if ( size.x == 0 || size.y == 0 ) size = pod::Vector2ui{uf::renderer::settings::width, uf::renderer::settings::height};
			float raidou = (float) size.x / (float) size.y;
		#if UF_ENV_DREAMCAST
			range.y = 32;
		#endif
		#if UF_USE_OPENVR
			if ( ext::openvr::enabled ) {
				uf::camera::projection( camera, ext::openvr::hmdProjectionMatrix(0, range.x, range.y), 0 );
				uf::camera::projection( camera, ext::openvr::hmdProjectionMatrix(1, range.x, range.y), 1 );
			} else
		#endif
			{
				uf::camera::projection( camera, uf::matrix::perspective( fov, raidou, range.x, range.y ) );
			}
		}
		uf::camera::update( camera );
	}
}

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerCameraBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerCameraBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)

void ext::PlayerCameraBehavior::initialize( uf::Object& self ) {
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<ext::PlayerCameraBehavior::Metadata>();

	auto& camera = this->getComponent<pod::Camera>();
	auto& cameraTransform = camera.transform;

	camera.stereoscopic = true;

	uf::description::load( self, metadata );


	cameraTransform.position = metadata.eye.position;
	cameraTransform.scale = metadata.eye.scale;
	cameraTransform.orientation = metadata.eye.orientation;

	cameraTransform.reference = metadata.fixed ? NULL : &transform;

	::projected( self );

	metadata.mouse.sensitivity = ::mouse.sensitivity;
	metadata.mouse.smoothing = ::mouse.smoothing;
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( metadata ); // its look, in a save's player
	this->addHook( "settings:window.mouse.sensitivity", [&]( uf::settings::Changed& ){ self.getComponent<ext::PlayerCameraBehavior::Metadata>().mouse.sensitivity = ::mouse.sensitivity; });
	this->addHook( "settings:window.mouse.smoothing", [&]( uf::settings::Changed& ){ self.getComponent<ext::PlayerCameraBehavior::Metadata>().mouse.smoothing = ::mouse.smoothing; });
}

void ext::PlayerCameraBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::PlayerCameraBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<pod::Camera>();
	auto& cameraTransform = camera.transform;

	auto axes = uf::transform::axes(transform);
	auto cameraAxes = uf::transform::axes(cameraTransform);

	if ( uf::renderer::states::resized && uf::renderer::settings::width > 0 && uf::renderer::settings::height > 0 ) {
		float fov = metadata.lens.fov * (3.14159265358f / 180.0f);
		float raidou = (float) uf::renderer::settings::width / (float) uf::renderer::settings::height;
		pod::Vector2f range = metadata.lens.clip;

		uf::camera::projection( camera, uf::matrix::perspective(fov, raidou, range.x, range.y) );
	}

	if ( this->hasComponent<ext::PlayerInputBehavior::Metadata>() ) {
		auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();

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

				if ( metadata.limit.current.x != metadata.limit.current.x || (metadata.limit.current.x < metadata.limit.max.x && metadata.limit.current.x > metadata.limit.min.x) ) {
					if ( this->hasComponent<pod::PhysicsBody>() ) {
						auto& physicsBody = this->getComponent<pod::PhysicsBody>();
						if ( physicsBody.object ) uf::physics::applyRotation( physicsBody, axes.up, lookDelta.x );
						else uf::transform::rotate( transform, axes.up, lookDelta.x );
					} else {
						uf::transform::rotate(transform, axes.up, lookDelta.x);
					}
				} else metadata.limit.current.x -= lookDelta.x;
			}

			if ( lookDelta.y != 0 ) {
				if ( metadata.invert.y ) lookDelta.y *= -1;
				metadata.limit.current.y += lookDelta.y;

				if ( metadata.limit.current.y != metadata.limit.current.y || (metadata.limit.current.y < metadata.limit.max.y && metadata.limit.current.y > metadata.limit.min.y) ) {
					uf::transform::rotate( cameraTransform, cameraAxes.right, lookDelta.y );
				} else metadata.limit.current.y -= lookDelta.y;
			}
		}
	}

	if ( metadata.fixed ) {
		cameraTransform.reference = NULL;
		cameraTransform.position = transform.position + metadata.offset;
	} else {
		if ( metadata.offset != pod::Vector3f{0,0,0} ) {
			metadata.intermediary.position = uf::quaternion::rotate( transform.orientation, metadata.offset );
			metadata.intermediary.reference = &transform;
			cameraTransform.reference = &metadata.intermediary;
		}
		if ( this->hasComponent<ext::PlayerInputBehavior::Metadata>() && this->hasComponent<ext::PlayerMovementBehavior::Metadata>() ) {
			auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();
			auto& movement = this->getComponent<ext::PlayerMovementBehavior::Metadata>();

			float targetRoll = -input.movement.x * 0.02f;
			metadata.viewRoll = std::lerp(metadata.viewRoll, targetRoll, 8.0f * ONE_OVER_SIXTY);

			float rollDelta = metadata.viewRoll - metadata.previousRoll;
			metadata.previousRoll = metadata.viewRoll;

			uf::transform::rotate(cameraTransform, cameraAxes.forward, rollDelta);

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


	uf::camera::update( camera );
}

void ext::PlayerCameraBehavior::render( uf::Object& self ) {}
void ext::PlayerCameraBehavior::destroy( uf::Object& self ) {}
#undef this
void ext::PlayerCameraBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !self.hasComponent<pod::Camera>() ) return;
	writer.quat( self.getComponent<pod::Camera>().transform.orientation );
	writer.vec3( limit.current );
}
void ext::PlayerCameraBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const auto orientation = reader.quat();
	const auto current = reader.vec3();
	if ( !reader.ok() || !self.hasComponent<pod::Camera>() ) return;
	self.getComponent<pod::Camera>().transform.orientation = orientation;
	limit.current = current;
	queued = {}; // (a look still to come is not the saved one's)
}
const uf::property::Table& ext::PlayerCameraBehavior::Metadata::properties() {
	using Self = ext::PlayerCameraBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "camera", {
		UF_PROPERTY( eye.position, "camera.position", "camera position" ).effects( EYE ),
		UF_PROPERTY( eye.scale, "camera.scale", "camera scale" ).effects( EYE ),
		UF_PROPERTY( eye.orientation, "camera.orientation", "initial camera orientation" ),
		UF_PROPERTY( offset, "camera.offset", "camera offset, rotated with it" ),
		UF_PROPERTY( fixed, "camera.settings.fixed", "camera does not rotate with it" ).effects( EYE ),
		UF_PROPERTY( invert, "camera.invert", "invert look, per axis" ),
		UF_PROPERTY( limit.min, "camera.limit.minima", "min turn per axis, radians; null = none" ),
		UF_PROPERTY( limit.max, "camera.limit.maxima", "max turn per axis; null = none" ),
		UF_PROPERTY( limit.current, "camera.limit.current", "current turn; null = unlimited" ),
		UF_PROPERTY( lens.fov, "camera.settings.fov", "field of view, degrees" ).range( 1, 179 ).effects( LENS ),
		UF_PROPERTY( lens.clip, "camera.settings.clip", "near and far planes, metres" ).effects( LENS ),
		UF_PROPERTY( lens.size, "camera.settings.size", "aspect size; none = window's" ).effects( LENS ),
		UF_PROPERTY( lens.ortho, "camera.ortho", "orthographic" ).effects( LENS ),
		UF_PROPERTY( lens.left, "camera.settings.left", "ortho left" ).effects( LENS ),
		UF_PROPERTY( lens.right, "camera.settings.right", "ortho right" ).effects( LENS ),
		UF_PROPERTY( lens.bottom, "camera.settings.bottom", "ortho bottom" ).effects( LENS ),
		UF_PROPERTY( lens.top, "camera.settings.top", "ortho top" ).effects( LENS ),
		UF_PROPERTY( lens.nearPlane, "camera.settings.near", "ortho near plane" ).effects( LENS ),
		UF_PROPERTY( lens.farPlane, "camera.settings.far", "ortho far plane" ).effects( LENS ),
	} );
	return table;
}
namespace {
	// a property change: its camera's projection, its camera's mount
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::PlayerCameraBehavior::Metadata>();
		if ( !self.hasComponent<pod::Camera>() ) return;
		if ( property.changes & ext::PlayerCameraBehavior::EYE ) {
			auto& cameraTransform = self.getComponent<pod::Camera>().transform;
			cameraTransform.position = metadata.eye.position;
			cameraTransform.scale = metadata.eye.scale;
			cameraTransform.reference = metadata.fixed ? NULL : &self.getComponent<pod::Transform<>>();
		}
		if ( property.changes & ext::PlayerCameraBehavior::LENS ) ::projected( self.as<uf::Object>() );
	}
	static uf::StaticInitialization playerCameraProperties( []{ uf::property::bind<ext::PlayerCameraBehavior::Metadata>( ::changed ); } );
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "Metadata", each global overwriting the last, so there is no global, only the component
UF_LUA_NATIVE( ext::PlayerCameraBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::PlayerCameraBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativePlayerCameraBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::PlayerCameraBehavior::Metadata>( ext::lua::state.lua_state(), "PlayerCameraBehavior::Metadata" )
				.field<&ext::PlayerCameraBehavior::Metadata::fixed>( "fixed" )
				.field<&ext::PlayerCameraBehavior::Metadata::offset>( "offset" )
				.field<&ext::PlayerCameraBehavior::Metadata::viewRoll>( "viewRoll" )
				.field<&ext::PlayerCameraBehavior::Metadata::viewPunch>( "viewPunch" )
				.field<&ext::PlayerCameraBehavior::Metadata::punchVelocity>( "punchVelocity" )
				.field<&ext::PlayerCameraBehavior::Metadata::lastYVelocity>( "lastYVelocity" )
				.field<&ext::PlayerCameraBehavior::Metadata::wasFloored>( "wasFloored" )
				.field<&ext::PlayerCameraBehavior::Metadata::stairOffset>( "stairOffset" )
				.done();
		} );
	} );
}
