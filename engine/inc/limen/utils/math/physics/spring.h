#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>

// spring bone: a point mass at the tip lagging behind the animation goal, after Source's jiggle bones
namespace pod {
	struct LIMEN_API SpringBone {
		static constexpr uint32_t FLEXIBLE = 0x01; // the tip is pulled to the goal by springs
		static constexpr uint32_t RIGID = 0x02;
		static constexpr uint32_t YAW = 0x04; // between `minYaw` and `maxYaw`
		static constexpr uint32_t PITCH = 0x08; // between `minPitch` and `maxPitch`
		static constexpr uint32_t ANGLE = 0x10; // within `angleLimit` of the goal
		static constexpr uint32_t LENGTH = 0x20;
		static constexpr uint32_t BASE = 0x40; // the base has a spring

		uint32_t flags = FLEXIBLE;
		// the bone's axes (sideways, up, along): unit and orthogonal; a left handed set is a mirrored model's
		pod::Vector3f left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
		float length = 0.1f;
		float gravity = 0.0f;
		float yawStiffness = 100.0f, yawDamping = 5.0f;
		float pitchStiffness = 100.0f, pitchDamping = 5.0f;
		float alongStiffness = 100.0f, alongDamping = 5.0f;
		float angleLimit = 0.0f; // radians
		float minYaw = -3.14159265f, maxYaw = 3.14159265f; // radians, about the bone's up
		float minPitch = -3.14159265f, maxPitch = 3.14159265f; // radians, about the bone's left
		float baseGravity = 0.0f, baseStiffness = 0.0f, baseDamping = 0.0f;
		pod::Vector3f baseMinimum = {}, baseMaximum = {}, baseFriction = {};
	};

	struct LIMEN_API SpringState {
		bool initialized = false;
		pod::Vector3f tip = {}, tipVelocity = {};
		pod::Vector3f base = {}, baseVelocity = {}, baseLast = {}, baseAcceleration = {};
	};

	struct LIMEN_API SpringFrame {
		pod::Vector3f position = {}, left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
	};
}

// what a spring bone can touch: spheres and capsules, kept out of or inside of
namespace pod {
	struct LIMEN_API SpringCollider {
		bool capsule = false;
		bool inside = false;
		pod::Vector3f head = {}, tail = {};
		float radius = 0.0f;
	};

	// VRM style bone (Verlet): tail keeps speed, pulled back to the animation, held at bone length
	struct LIMEN_API SpringLink {
		float stiffness = 1.0f;
		float drag = 0.4f;
		float gravity = 0.0f;
		pod::Vector3f gravityDirection = { 0, -1, 0 };
		float radius = 0.0f; // how thick the tail is, for the colliders
	};

	struct LIMEN_API SpringTail {
		bool initialized = false;
		pod::Vector3f current = {}, previous = {};
	};
}

namespace limen {
	namespace physics {
		namespace spring {
			// pushes a point of a radius out of the colliders, true if moved, `normal` is the last push
			bool LIMEN_API collide( pod::Vector3f& point, float radius, const pod::SpringCollider* colliders, size_t count, pod::Vector3f* normal = NULL );
			void LIMEN_API reset( pod::SpringTail& tail, const pod::Vector3f& at );
			// one Verlet step of a bone's tail, `dt` about 1/60 s; returns the new tail
			pod::Vector3f LIMEN_API step( const pod::SpringLink& link, pod::SpringTail& tail, const pod::Vector3f& origin, const pod::Vector3f& direction, float length, const pod::SpringCollider* colliders, size_t count, float dt );
		}
	}
}

namespace limen {
	namespace physics {
		namespace spring {
			void LIMEN_API reset( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale = 1.0f );
			// steps `dt` seconds (0.01 is where the springs are stable), `down` is the way things fall
			pod::SpringFrame LIMEN_API step( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale, const pod::Vector3f& down, float dt, const pod::SpringCollider* colliders = NULL, size_t count = 0 );
			bool LIMEN_API still( const pod::SpringState& state, float tolerance = 1.0e-4f );
		}
	}
}
