#pragma once

#include <limen/config.h>
#include <limen/utils/math/physics/ik.h>
#include <limen/utils/math/physics/spring.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/engine/property/property.h>
#include <cmath>

namespace limen {
	namespace physics {
		class World;
	}
}

// runs after the animation, before the joint matrices: ik chains and spring bones (jiggle)
namespace pod {

	struct LIMEN_API Rig {
		struct Chain {
			limen::stl::string name;
			limen::stl::vector<int32_t> joints; // the nodes
			limen::stl::vector<pod::IKJoint> limits;
			pod::Vector3f pole = {};
			// current goal, world space
			bool targeted = false;
			pod::Vector3f target = {};
			float weight = 1.0f;
			bool rotated = false;
			pod::Quaternion<> rotation = { 0, 0, 0, 1 };
			float rotationWeight = 1.0f;
			limen::stl::vector<size_t> driven;
			// foot: end joint height above the sole, and the ground's goal for it
			float sole = 0.0f;
			bool grounded = false;
			pod::Vector3f groundTarget = {};
			pod::Quaternion<> groundRotation = { 0, 0, 0, 1 };
			float groundWeight = 0.0f;
			float lift = 0.0f;
			pod::Vector3f normal = { 0, 1, 0 };
			// where the foot was put down, while the animation has it grounded
			bool latched = false;
			pod::Vector3f latch = {};
		};

		// where an animation has a chain on the ground, in cycles (0 to 1): hold starts, is full, lets go
		struct Rule {
			size_t chain = 0; // of `chains`
			int32_t type = 3;
			float start = 0.0f, peak = 0.0f, tail = 1.0f, end = 1.0f;
		};

		// feet on uneven ground: ray down from each foot, body lowered to the lowest
		struct Ground {
			bool enabled = false;
			bool lock = false;
			limen::stl::vector<size_t> feet; // entries of `chains`
			int32_t body = -1;
			size_t bodyDriven = 0;
			float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0.0f;
			bool align = true;
			float drop = 0.0f;
			const limen::physics::World* world = NULL;
		};

		struct Spring {
			int32_t node = -1;
			pod::SpringBone bone;
			pod::SpringState state;
			size_t driven = 0; // its entry of `Rig::driven`
			// where the bone's goal was last time: a jump is a teleport not a swing, and a still bone isn't simulated
			pod::SpringFrame lastGoal;
			bool hasLast = false;
			int stillFrames = 0;
			pod::Quaternion<> delta = { 0, 0, 0, 1 };
			pod::Vector3f offset = {};
			limen::stl::vector<size_t> colliders;
		};

		// a shape spring bones are kept out of or in, `local` in the node's space, `world` this tick
		struct Collider {
			limen::stl::string name;
			int32_t node = -1;
			pod::SpringCollider local, world;
		};

		struct Group {
			struct Bone {
				int32_t node = -1;
				pod::SpringLink link;
				pod::SpringTail tail;
				pod::Vector3f axis = { 0, 1, 0 }; // toward the tail, in the bone's own axes
				float length = 0.07f; // to it, in the graph's units
				size_t driven = 0;
				pod::Quaternion<> delta = { 0, 0, 0, 1 };
			};
			limen::stl::string name;
			limen::stl::vector<Bone> bones;
			limen::stl::vector<size_t> colliders;
			float accumulated = 0.0f;
			pod::Vector3f lastRoot = {};
			bool hasLast = false;
		};

		// a node this controls and what the animation had it at, put back before each stage if untouched
		struct Driven {
			int32_t node = -1;
			pod::Quaternion<> base = { 0, 0, 0, 1 }, written = { 0, 0, 0, 1 };
			pod::Vector3f basePosition = {}, writtenPosition = {};
			bool valid = false;
		};

		bool stale = true; // rebuilt before the next solve
		limen::stl::vector<Chain> chains;
		limen::stl::vector<Spring> springs;
		limen::stl::vector<Collider> colliders;
		limen::stl::vector<Group> groups;
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Rule>> rules;
		Ground ground;
		limen::stl::vector<Driven> driven;
		bool active = false;
	};

	// rig and ragdoll settings from the description, by node name: built into pod::Rig with the rig, the ragdoll's by limen::animator::rigRagdoll
	namespace rig {
		// degrees about each axis; rest NAN: the node's
		struct LIMEN_API Limit { pod::Vector3f min = {}, max = {}; pod::Vector4f rest = { NAN, NAN, NAN, NAN }; static const limen::property::Table& properties(); };
		struct LIMEN_API Chain { limen::stl::string name; limen::stl::vector<limen::stl::string> joints; pod::Vector3f pole = {}; float sole = 0; limen::stl::unordered_map<limen::stl::string, Limit> limits; static const limen::property::Table& properties(); };
		// a jiggle bone as pod::SpringBone; stiffness, damping and limits are pairs
		struct LIMEN_API Spring {
			limen::stl::string bone;
			uint32_t flags = pod::SpringBone::FLEXIBLE;
			pod::Vector3f left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
			float length = 0.1f, gravity = 0, angle = 0;
			pod::Vector2f yaw = { 100, 5 }, pitch = { 100, 5 }, along = { 100, 5 }, yawLimit = { -3.14159265f, 3.14159265f }, pitchLimit = { -3.14159265f, 3.14159265f };
			struct { float gravity = 0, stiffness = 0, damping = 0; pod::Vector3f min = {}, max = {}, friction = {}; } base;
			limen::stl::vector<limen::stl::string> colliders;
			static const limen::property::Table& properties();
		};
		// a spring chain's bone; NAN fields take the chain's
		struct Bone { limen::stl::string node; float stiffness = NAN, drag = NAN, gravity = NAN, radius = NAN; pod::Vector3f gravityDir = { NAN, NAN, NAN }; static const limen::property::Table& properties(); };
		struct Group { limen::stl::string name; limen::stl::vector<limen::stl::string> colliders; float stiffness = 1.0f, drag = 0.4f, gravity = 0, radius = 0; pod::Vector3f gravityDir = { 0, -1, 0 }; limen::stl::vector<Bone> bones; static const limen::property::Table& properties(); };
		struct Collider { limen::stl::string name, node, shape = "sphere"; bool inside = false; pod::Vector3f offset = {}, tail = {}; float radius = 0; static const limen::property::Table& properties(); };
		struct LIMEN_API Rule { limen::stl::string chain; int32_t type = 3; float start = 0, peak = 0, tail = 1, end = 1; static const limen::property::Table& properties(); };
		struct Ground { limen::stl::vector<limen::stl::string> feet; float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0; bool align = true, lock = false; limen::stl::string body; };
		// bodies by joint, limits by child: min and max about each axis, pose in degrees by joint
		struct Hull { pod::Vector3f center = {}; limen::stl::vector<float> points; limen::stl::vector<uint32_t> indices; static const limen::property::Table& properties(); };
		struct LIMEN_API Body { limen::stl::string name, surfaceprop; float mass = 0, damping = -1, rotdamping = -1; Hull hull; static const limen::property::Table& properties(); };
		struct LIMEN_API Constraint { limen::stl::string child; float limits[6] = {}; static const limen::property::Table& properties(); };
		struct Ragdoll {
			limen::stl::vector<Body> bodies;
			limen::stl::vector<Constraint> constraints;
			bool hulls = true;
			limen::stl::string animation;
			float time = 0;
			limen::stl::unordered_map<limen::stl::string, pod::Vector3f> pose;
			limen::stl::string selfCollide; // all, none, pairs; empty: pairs when `collide` lists some, else none
			limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> collide;
			// its limbs meet the world and ragdolls alone (Source's death ragdolls, client-side debris): no one walks into them, nothing that moves
			// pushes them; a shot still meets them
			bool debris = false;
		};
	}
}
