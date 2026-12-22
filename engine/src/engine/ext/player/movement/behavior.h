#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>
#include <uf/engine/record/record.h>

namespace ext {
	namespace PlayerMovementBehavior {
		// property change flags
		enum Changes : uint32_t { NOCLIP = 1 }; // its body's gravity and collision
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct Settings {
				float crouch = -1.0f;
				float rotate = 1.0f;
				float move = 4.0f;
				float run = 8.0f;
				float walk = 1.0f;
				float air = 1.0f;
				float stepHeight = 0.45f; // the game's 18 units
				bool strafe = true;
				pod::Vector3f jump = {0, 8, 0};
				float swim = 3.0f;
				float climb = 3.0f; // ladder speed, m/s
			} settings;

			bool walking = false;
			bool running = false;
			bool crouching = false;
			bool floored = true;
			bool noclipped = false; // `system.noclipped`: initial and current state
			bool deltaCrouch = false;
			bool swimming = false;
			bool climbing = false; // on a ladder
			pod::Vector3f ladder = {}; // the ladder's facing
			bool useHeld = false;
			float mounting = 0.0f;
			pod::Vector3f mountAt = {}, mountOther = {};
			float release = 0.0f;
			bool settling = false;
			struct { size_t uid = 0; pod::Vector3f velocity = {}; } ground; // entity stood on last tick, and its velocity

			// its state in a record (a save's player) that a load would reset: crouched (its body's shape), on a ladder (which way it faces)
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
			static const uf::property::Table& properties();
		);
	}
}