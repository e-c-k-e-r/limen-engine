#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace PlayerCameraBehavior {
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { LENS = 1, EYE = 2 }; // its camera's projection, where its camera is on it
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				pod::Vector3f current = {NAN, NAN, NAN}; // how far it has turned, radians (NaN: not counted, so not limited)
				pod::Vector3f min = {NAN, NAN, NAN};
				pod::Vector3f max = {NAN, NAN, NAN};
			} limit;
			pod::Vector3t<bool> invert = {};
			pod::Vector2f queued = {};

			pod::Vector3f offset = {};
			pod::Transform<> intermediary;

			bool fixed = false;

			// its camera as it is created: where it is on it, and its lens
			struct {
				pod::Vector3f position = {};
				pod::Vector3f scale = { 1, 1, 1 };
				pod::Quaternion<> orientation = { 0, 0, 0, 1 };
			} eye;
			struct {
				bool ortho = false;
				float fov = 120.0f; // degrees
				pod::Vector2f clip = { 0.1f, 64.0f };
				pod::Vector2ui size = {}; // (none: the window's)
				float left = 0.0f, right = 0.0f, bottom = 0.0f, top = 0.0f, nearPlane = 0.0f, farPlane = 0.0f; // an ortho's
			} lens;

			struct {
				pod::Vector2f sensitivity = {1, 1};
				pod::Vector2f smoothing = {0, 0};
			} mouse;

			float viewRoll = 0.0f;
			float previousRoll = 0.0f;
			float viewPunch = 0.0f;
			float previousPunch = 0.0f;
			float punchVelocity = 0.0f;
			float lastYVelocity = 0.0f;
			bool wasFloored = true;
			float stairOffset = 0.0f;
			float previousStairOffset = 0.0f;

			static const uf::property::Table& properties();
		);
	}
}