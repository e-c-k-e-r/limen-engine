#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/engine/property/property.h>
#include <limen/engine/record/record.h>

namespace limen {
	namespace PlayerCameraBehavior {
		// its view kicked by degrees up, right and rolled (Source's ViewPunch: the spring's speed given twenty times it); false: no such camera
		bool kick( limen::Object&, const pod::Vector3f& degrees );
		// its view shaken: as much as `amplitude` metres (and a quarter of it in degrees rolled), anew `frequency` times a second, less and less
		// over `seconds` (Source's env_shake, ScreenShake); a stronger one in its place; false: no such camera
		bool shake( limen::Object&, float amplitude, float frequency, float seconds );
		// its eye carried `by` metres ahead over `out` seconds, then back over `back` (Dark's player motions: a swing's lunge, kMoWeaponSwing); false:
		// no such camera
		bool lunge( limen::Object&, float by, float out, float back );
		// property change flags
		enum Changes : uint32_t { LENS = 1, EYE = 2 }; // its camera's projection, its camera's mount
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				pod::Vector3f current = {NAN, NAN, NAN}; // radians turned; NaN: not tracked, so not limited (its pitch is always: its eye's, which never passes straight up or down)
				pod::Vector3f min = {NAN, NAN, NAN};
				pod::Vector3f max = {NAN, NAN, NAN};
			} limit;
			pod::Vector3t<bool> invert = {};
			pod::Vector2f queued = {};

			pod::Vector3f offset = {};
			pod::Transform<> intermediary;

			bool fixed = false;

			// its camera on creation: mount and lens
			struct {
				pod::Vector3f position = {};
				pod::Vector3f scale = { 1, 1, 1 };
				pod::Quaternion<> orientation = { 0, 0, 0, 1 };
			} eye;
			struct {
				bool ortho = false;
				float fov = 120.0f; // degrees
				pod::Vector2f clip = { 0.1f, 64.0f };
				pod::Vector2ui size = {}; // 0: the window's
				float left = 0.0f, right = 0.0f, bottom = 0.0f, top = 0.0f, nearPlane = 0.0f, farPlane = 0.0f; // an ortho's
			} lens;

			struct {
				pod::Vector2f sensitivity = {1, 1};
				pod::Vector2f smoothing = {0, 0};
			} mouse;

			float viewRoll = 0.0f;
			float viewPunch = 0.0f;
			float previousPunch = 0.0f;
			float punchVelocity = 0.0f;
			float lastYVelocity = 0.0f;
			bool wasFloored = true;
			float stairOffset = 0.0f;
			float previousStairOffset = 0.0f;
			// a kick (a weapon's: Source's ViewPunch), degrees up, right, rolled: a damped spring of the camera's turn back to none (DecayPunchAngle)
			struct { pod::Vector3f angle = {}, velocity = {}; } punch;
			pod::Quaternion<> applied = { 0, 0, 0, 1 }; // the kick and the roll put on its pitch last tick
			// the roll a portal left it (radians), eased back to level at a rate (degrees/s) that grows to Portal 1's (FixTeleportationRoll)
			struct { float roll = 0.0f, rate = 0.0f; } portal;
			// a shake: how much, how often, for how long from when; where it aims now; what of it was put on the camera last tick
			struct { float amplitude = 0.0f, frequency = 0.0f, seconds = 0.0f; double start = -1.0, next = 0.0; pod::Vector3f aim = {}; float aimRoll = 0.0f, roll = 0.0f; pod::Vector3f applied = {}; } shaking;
			// a lunge: how far, out and back over how long, from when (-1 none); what of it was put on the camera last tick
			struct { float by = 0.0f, out = 0.0f, back = 0.0f; double start = -1.0; pod::Vector3f applied = {}; } lunging;
			// its head's bob as it walks (Dark's player head, its footfalls'): down and to the side (to each in turn) at each step's middle, metres; its
			// roll as it strafes, radians at a full strafe (none: Source's sv_rollangle 0); how much of it there is now, eased in and out; what of it was
			// put on the camera last tick
			struct { float down = 0.0f, side = 0.0f, roll = 0.02f; float weight = 0.0f; pod::Vector3f applied = {}; } bob;

			// its look in a record (a save's player): its camera's turn about the body, and how far it is turned
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
			static const limen::property::Table& properties();
		);
	}
}