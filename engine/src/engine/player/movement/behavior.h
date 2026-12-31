#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>
#include <limen/engine/record/record.h>

namespace limen {
	namespace PlayerMovementBehavior {
		// property change flags
		enum Changes : uint32_t { NOCLIP = 1 }; // its body's gravity and collision
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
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
				// a game's way of moving (Source's gamemovement, Dark's player physics): its speed backwards and sideways, a share of its speed ahead, and
				// crouched; how fast it gets to its speed, on the ground and in the air, a share of it a second (sv_accelerate, sv_airaccelerate); how fast
				// it slows on the ground, a share of its speed a second, of no less than `stop` (sv_friction, sv_stopspeed)
				float back = 1.0f, side = 1.0f, crouched = 1.0f / 3.0f;
				float accelerate = 10.0f, airAccelerate = 10.0f;
				float friction = 4.0f, stop = 2.54f;
				// its steps: from `least` fast across the ground, one each of `every`'s seconds, the first walking, the second from 5.59 m/s (Source's 0.4
				// and 0.3, a tenth more crouched), or, a stride given, each of its metres (System Shock 2's: the first up to 1.52 m/s, the second from 4.57)
				struct { pod::Vector2f every = { 0.4f, 0.3f }; pod::Vector2f stride = {}; float least = 2.29f; } steps;
			} settings;
			// the steps it has taken, and how far it is into the next (0 to 1); one is due as it starts walking (runtime)
			uint32_t stepsTaken = 0;
			float stepPhase = 0.0f;
			bool stepDue = true;

			bool walking = false;
			bool running = false;
			bool crouching = false;
			bool floored = true;
			bool noclipped = false; // `system.noclipped`: initial and current state
			pod::Vector3f unclipped = { NAN, NAN, NAN }; // its own gravity, given back as noclip ends (none: the world's) (runtime)
			bool deltaCrouch = false;
			bool swimming = false;
			bool climbing = false; // on a ladder
			pod::Vector3f ladder = {}; // the ladder's facing
			bool useHeld = false;
			float mounting = 0.0f;
			pod::Vector3f mountAt = {}, mountOther = {};
			bool dismounting = false; // going to a ladder's dismount, not onto it
			bool climbsOn = false; // taken by walking at it (a useable ladder's foot): it climbs on as the walk goes on, not settling first
			float release = 0.0f;
			bool settling = false;
			struct { size_t uid = 0; pod::Vector3f velocity = {}; } ground; // entity stood on last tick, and its velocity

			// its state in a record (a save's player) that a load would reset: crouched (its body's shape), on a ladder (which way it faces)
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
			static const limen::property::Table& properties();
		);
	}
}