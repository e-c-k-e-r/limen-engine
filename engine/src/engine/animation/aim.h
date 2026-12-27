#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a model that turns to look at the player while it sees it in range: one bone turned about its model's up (yaw), one under it about its model's
// right (pitch), at a speed, within limits; by I/O on and off, and let fall (its body, held still, moves: Portal's npc_security_camera's Ragdoll)
namespace limen {
	namespace AimBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string yaw = "", pitch = ""; // its bones by name
			float speed = 70.0f; // degrees a second
			float range = 38.0f; // metres
			pod::Vector2f yawLimits = { -180, 180 }, pitchLimits = { -90, 90 }; // degrees
			bool on = true;
			// runtime: its bones, their rest turns and the axes they turn about (their parents' space), where they are turned to
			struct { bool ready = false; int32_t yaw = -1, pitch = -1; pod::Quaternion<> yawRest = { 0, 0, 0, 1 }, pitchRest = { 0, 0, 0, 1 }; pod::Vector3f yawAxis = { 0, 1, 0 }, pitchAxis = { 1, 0, 0 }; pod::Vector2f turned = {}; double last = -1.0; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// the yaw and pitch, degrees, that look from its model's forward (+z, up +y) along `direction` in its own space
		pod::Vector2f LIMEN_API anglesOf( const pod::Vector3f& direction );
	}
}
