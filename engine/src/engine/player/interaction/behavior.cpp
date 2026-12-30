#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include "../input/behavior.h"

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/ext/json/json.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/camera/camera.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/math/physics.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerInteractionBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerInteractionBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this (&self)

void limen::PlayerInteractionBehavior::initialize(limen::Object& self) {
	auto& metadata = this->getComponent<limen::PlayerInteractionBehavior::State>();
	
	limen::description::load( self, metadata );
}

void limen::PlayerInteractionBehavior::tick(limen::Object& self) {
	if (!this->hasComponent<limen::PlayerInputBehavior::State>()) return;
	if (!this->hasComponent<pod::PhysicsBody>()) return; // We need a physics body for the raycast!

	auto& input = this->getComponent<limen::PlayerInputBehavior::State>();
	auto& metadata = this->getComponent<limen::PlayerInteractionBehavior::State>();
	auto& physicsBody = this->getComponent<pod::PhysicsBody>();

	// a use as it is pressed (held, a prop taken hold of was let go again every quarter second: the Dreamcast's longer presses)
	const bool usePressed = input.use && !metadata.useHeld;
	metadata.useHeld = input.use;
	if ( usePressed ) {
		auto& camera = this->getComponent<pod::Camera>();
		auto cameraTransform = camera.transform;
		auto flattened = limen::transform::flatten(cameraTransform);
		auto axes = limen::transform::axes( flattened );

		pod::Vector3f center = flattened.position;
		pod::Vector3f direction = axes.forward;

		// (through what portals it looks through: what is past one is used, taken hold of, there)
		pod::RayQuery query = physicsBody.world ? limen::physics::rayCastThrough( pod::Ray{center, direction}, *physicsBody.world, &physicsBody, metadata.length ) : limen::physics::rayCast( pod::Ray{center, direction}, physicsBody, metadata.length );

		limen::Object* pointer = query.hit ? query.body->object : NULL;
		float depth = query.hit ? query.contact.penetration : -1;

		limen::PlayerInteractionBehavior::Use payload;
		payload.user = this->uid();
		payload.uid = pointer ? pointer->uid() : 0;
		payload.depth = depth;

		if ( pointer ) {
			pointer->lazyCallHook("entity:Use.%UID%", payload);
			limen::io::use( *pointer, this->uid() ); // (its use's outputs)
		}
		this->lazyCallHook("entity:Use.%UID%", payload);
	}
}

void limen::PlayerInteractionBehavior::render(limen::Object& self) {}
void limen::PlayerInteractionBehavior::destroy(limen::Object& self) {}

#undef this
const limen::property::Table& limen::PlayerInteractionBehavior::State::properties() {
	using Self = limen::PlayerInteractionBehavior::State;
	static const auto table = limen::property::table<Self>( "use", {
		LIMEN_PROPERTY( length, "use.length", "use reach, metres" ).min( 0 ),
	} );
	return table;
}
namespace {
	static limen::init::Registration playerInteractionProperties( []{ limen::property::bind<limen::PlayerInteractionBehavior::State>(); } );
}
const limen::property::Table& limen::PlayerInteractionBehavior::Use::properties() {
	using Self = limen::PlayerInteractionBehavior::Use;
	static const auto table = limen::property::table<Self>( "use", {
		LIMEN_PROPERTY( user, "user", "the uid of who uses it" ),
		LIMEN_PROPERTY( uid, "uid", "the uid of what is used, 0 none" ),
		LIMEN_PROPERTY( depth, "depth", "how far into it the use reached, -1 nothing" ),
	} );
	return table;
}
