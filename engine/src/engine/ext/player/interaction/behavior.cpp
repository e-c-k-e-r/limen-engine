#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include "../input/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/math/physics.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerInteractionBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerInteractionBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)

void ext::PlayerInteractionBehavior::initialize(uf::Object& self) {
	auto& metadata = this->getComponent<ext::PlayerInteractionBehavior::Metadata>();
	
	uf::description::load( self, metadata );
}

void ext::PlayerInteractionBehavior::tick(uf::Object& self) {
	if (!this->hasComponent<ext::PlayerInputBehavior::Metadata>()) return;
	if (!this->hasComponent<pod::PhysicsBody>()) return; // We need a physics body for the raycast!

	auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();
	auto& metadata = this->getComponent<ext::PlayerInteractionBehavior::Metadata>();
	auto& physicsBody = this->getComponent<pod::PhysicsBody>();

	TIMER(0.25, input.use) {
		auto& camera = this->getComponent<uf::Camera>();
		auto cameraTransform = camera.getTransform();
		auto flattened = uf::transform::flatten(cameraTransform);
		auto axes = uf::transform::axes( flattened );

		pod::Vector3f center = flattened.position;
		pod::Vector3f direction = axes.forward;

		pod::RayQuery query = uf::physics::rayCast( pod::Ray{center, direction}, physicsBody, metadata.length );

		uf::Object* pointer = query.hit ? query.body->object : NULL;
		float depth = query.hit ? query.contact.penetration : -1;

		ext::PlayerInteractionBehavior::Use payload;
		payload.user = this->getUid();
		payload.uid = pointer ? pointer->getUid() : 0;
		payload.depth = depth;

		if ( pointer ) {
			pointer->lazyCallHook("entity:Use.%UID%", payload);
			uf::io::use( *pointer, this->getUid() ); // (its use's outputs)
		}
		this->lazyCallHook("entity:Use.%UID%", payload);
	}
}

void ext::PlayerInteractionBehavior::render(uf::Object& self) {}
void ext::PlayerInteractionBehavior::destroy(uf::Object& self) {}

#undef this
const uf::property::Table& ext::PlayerInteractionBehavior::Metadata::properties() {
	using Self = ext::PlayerInteractionBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "use", {
		UF_PROPERTY( length, "use.length", "use reach, metres" ).min( 0 ),
	} );
	return table;
}
namespace {
	static uf::StaticInitialization playerInteractionProperties( []{ uf::property::bind<ext::PlayerInteractionBehavior::Metadata>(); } );
}
const uf::property::Table& ext::PlayerInteractionBehavior::Use::properties() {
	using Self = ext::PlayerInteractionBehavior::Use;
	static const auto table = uf::property::table<Self>( "use", {
		UF_PROPERTY( user, "user", "the uid of who uses it" ),
		UF_PROPERTY( uid, "uid", "the uid of what is used, 0 none" ),
		UF_PROPERTY( depth, "depth", "how far into it the use reached, -1 nothing" ),
	} );
	return table;
}
