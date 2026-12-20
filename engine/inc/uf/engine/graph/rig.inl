#include <uf/utils/math/physics/ik.h>
#include <uf/utils/math/physics/spring.h>
#include <cmath>

// runs after the animation, before the joint matrices: ik chains and spring bones (jiggle)
namespace pod {
	struct World;

	struct UF_API Rig {
		struct Chain {
			uf::stl::string name;
			uf::stl::vector<int32_t> joints; // the nodes
			uf::stl::vector<pod::IKJoint> limits;
			pod::Vector3f pole = {};
			// what is asked of it now, in the world
			bool targeted = false;
			pod::Vector3f target = {};
			float weight = 1.0f;
			bool rotated = false;
			pod::Quaternion<> rotation = { 0, 0, 0, 1 };
			float rotationWeight = 1.0f;
			uf::stl::vector<size_t> driven;
			// foot: end joint height above the sole, and what the ground asks of it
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
			uf::stl::vector<size_t> feet; // entries of `chains`
			int32_t body = -1;
			size_t bodyDriven = 0;
			float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0.0f;
			bool align = true;
			float drop = 0.0f;
			const pod::World* world = NULL;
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
			uf::stl::vector<size_t> colliders;
		};

		// a shape spring bones are kept out of or in, `local` in the node's space, `world` this tick
		struct Collider {
			uf::stl::string name;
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
			uf::stl::string name;
			uf::stl::vector<Bone> bones;
			uf::stl::vector<size_t> colliders;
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

		bool stale = true; // (what it is made of changed: made again before it is solved next)
		uf::stl::vector<Chain> chains;
		uf::stl::vector<Spring> springs;
		uf::stl::vector<Collider> colliders;
		uf::stl::vector<Group> groups;
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Rule>> rules;
		Ground ground;
		uf::stl::vector<Driven> driven;
		bool active = false;
	};

	// what a graph's rig and its ragdoll are made of, as its description says them (its importer's), by its nodes' names: read into pod::Rig as its
	// graph's rig is made (uf::graph's rig), its ragdoll's as it falls (uf::graph::rigRagdoll). Its lists' parts, each a table's
	namespace rig {
		// a joint's limits: about each axis (degrees), and where it rests (none said: its node's)
		struct Limit { pod::Vector3f min = {}, max = {}; pod::Vector4f rest = { NAN, NAN, NAN, NAN }; static const uf::property::Table& properties(); };
		struct Chain { uf::stl::string name; uf::stl::vector<uf::stl::string> joints; pod::Vector3f pole = {}; float sole = 0; uf::stl::unordered_map<uf::stl::string, Limit> limits; static const uf::property::Table& properties(); };
		// a jiggle bone: pod::SpringBone's, its stiffness and damping each a pair, its limits' too
		struct Spring {
			uf::stl::string bone;
			uint32_t flags = pod::SpringBone::FLEXIBLE;
			pod::Vector3f left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
			float length = 0.1f, gravity = 0, angle = 0;
			pod::Vector2f yaw = { 100, 5 }, pitch = { 100, 5 }, along = { 100, 5 }, yawLimit = { -3.14159265f, 3.14159265f }, pitchLimit = { -3.14159265f, 3.14159265f };
			struct { float gravity = 0, stiffness = 0, damping = 0; pod::Vector3f min = {}, max = {}, friction = {}; } base;
			uf::stl::vector<uf::stl::string> colliders;
			static const uf::property::Table& properties();
		};
		// a spring chain's bone, what it says over its chain's (none: its chain's)
		struct Bone { uf::stl::string node; float stiffness = NAN, drag = NAN, gravity = NAN, radius = NAN; pod::Vector3f gravityDir = { NAN, NAN, NAN }; static const uf::property::Table& properties(); };
		struct Group { uf::stl::string name; uf::stl::vector<uf::stl::string> colliders; float stiffness = 1.0f, drag = 0.4f, gravity = 0, radius = 0; pod::Vector3f gravityDir = { 0, -1, 0 }; uf::stl::vector<Bone> bones; static const uf::property::Table& properties(); };
		struct Collider { uf::stl::string name, node, shape = "sphere"; bool inside = false; pod::Vector3f offset = {}, tail = {}; float radius = 0; static const uf::property::Table& properties(); };
		struct Rule { uf::stl::string chain; int32_t type = 3; float start = 0, peak = 0, tail = 1, end = 1; static const uf::property::Table& properties(); };
		struct Ground { uf::stl::vector<uf::stl::string> feet; float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0; bool align = true, lock = false; uf::stl::string body; };
		// a ragdoll: its bodies (by joint: mass, damping, surface, a hull), its joints' limits (by child: min and max about each axis), whether its hulls are
		// used, the animation and time it starts in, a pose over it (degrees by joint), which of its bodies collide (all, none, the pairs said)
		struct Hull { pod::Vector3f center = {}; uf::stl::vector<float> points; uf::stl::vector<uint32_t> indices; static const uf::property::Table& properties(); };
		struct Body { uf::stl::string name, surfaceprop; float mass = 0, damping = -1, rotdamping = -1; Hull hull; static const uf::property::Table& properties(); };
		struct Constraint { uf::stl::string child; float limits[6] = {}; static const uf::property::Table& properties(); };
		struct Ragdoll {
			uf::stl::vector<Body> bodies;
			uf::stl::vector<Constraint> constraints;
			bool hulls = true;
			uf::stl::string animation;
			float time = 0;
			uf::stl::unordered_map<uf::stl::string, pod::Vector3f> pose;
			uf::stl::string selfCollide; // (none said: the pairs, where it says some)
			uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> collide;
		};
	}
}
