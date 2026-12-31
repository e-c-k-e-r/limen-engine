#pragma once

#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/shapes.h>
#include <limen/utils/math/transform.h>

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/stack.h>

#include <limen/utils/mesh/bvh.h>

#include <cfloat>
#include <atomic>
#include <mutex>

namespace limen {
	class LIMEN_API Entity;
	typedef limen::Entity Object;
	struct Mesh;
}

#define ASSERT_COLLIDER_TYPES( A, B ) LIMEN_ASSERT( a.collider.type == pod::ShapeType::A && b.collider.type == pod::ShapeType::B );

#define REORIENT_NORMALS_ON_FETCH 0
#define REORIENT_NORMALS_ON_CONTACT 0

#define REVERSE_COLLIDER( a, b, fun )\
	auto start = manifold.points.size();\
	if ( !::fun( b, a, manifold ) ) return false;\
	for ( auto i = start; i < manifold.points.size(); ++i ) manifold.points[i].normal = -manifold.points[i].normal;\
	return true;

// Forward declates
namespace limen {
	namespace physics {
		class World;
	}
}
namespace pod {
	struct PhysicsBody;
}

// GJK
namespace pod {
	struct SupportPoint {
		pod::Vector3f p;
		pod::Vector3f pA;
		pod::Vector3f pB;
	};

	struct Simplex {
		limen::stl::vector<pod::SupportPoint> pts;
	};

	struct Face {
		pod::SupportPoint a, b, c;
		pod::Vector3f normal;
		float distance;
	};
}

// Constraints
namespace pod {
	enum class ConstraintType {
		BALL_AND_SOCKET,
		HINGE,
		CONE_TWIST,
		RAGDOLL,
		SLIDER,
		DISTANCE,
		WELD,
		SPRING,
		PIN,
		MOTOR, // its motor alone, about an axis of B's (hinge.localAxisB): turns B without holding it anywhere
		APART, // holds nothing: the two only do not meet (with `collide` off: Source's logic_collision_pair)
		//CONTACT
	};

	// cannot provide default initialization values as that makes them non-trivial for unions
	struct BallSocket {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
	};

	struct Hinge {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector2f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;
	};
	
	struct ConeTwist {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localTwistAxisA;
		pod::Vector3f localTwistAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;

		float swingLimit; // M_PI / 4.0f;
		float twistLimit; // M_PI / 8.0f;
	};

	// ball and socket limited about three axes of its own, as source ragdoll constraints are
	struct Ragdoll {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector3f accumulatedAngularImpulse; // about each axis of B

		pod::Quaternion<> restRelative;
		pod::Vector3f lower; // radians
		pod::Vector3f upper;
	};

	struct Slider {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector2f accumulatedLinearImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;

		float lowerLimit;
		float upperLimit;
		float accumulatedLimitImpulse;
	};

	struct Distance {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		float accumulatedImpulse;
		float targetDistance;
		bool isRope; // to-do: rename to something more generic
	};

	struct Weld {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedLinearImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;
	};

	struct Spring {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;
		
		float accumulatedImpulse;

		float restLength;
		float stiffness;
		float damping;
	};

	// soft spring holding a body point at a world point, for ragdoll limbs to reach a hand
	struct Pin {
		pod::Vector3f localAnchor;
		pod::Vector3f target;
		pod::Vector3f accumulatedImpulse;
		float frequency;
		float damping;
		float maxForce;
		float mass;
	};

	struct Motor {
		bool enabled = false;
		float targetVelocity = 0.0f;
		union {
			float maxMotorForce;
			float maxMotorTorque;
		};
		float accumulatedMotorImpulse = 0.0f;
	};

	// this /could/ mirror the above joint-based constraints
	// every member has a value, unset friction directions were stack garbage (NaN)
	struct Contact {
		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		float penetration = 0.0f;

		pod::Vector3f localA = {};
		pod::Vector3f localB = {};

		// warm-start cached values
		int lifetime = 0;
		pod::Vector3f tangent = {};
		pod::Vector3f tangent2 = {};
		float accumulatedNormalImpulse = 0.0f;
		float accumulatedTangentImpulse = 0.0f; // along tangent
		float accumulatedTangentImpulse2 = 0.0f; // along tangent2
		float accumulatedRollingImpulse = 0.0f;
		float accumulatedRollingImpulse2 = 0.0f; // ...and about tangent2
		float accumulatedSpinImpulse = 0.0f;
		float accumulatedPseudoImpulse = 0.0f;
		float approach = 0.0f;
		float restitutionVelocity = 0.0f;
		// what the velocity iterations take as given (nothing moves while they run), computed once a step by impl::prepareFriction:
		// the offsets from the bodies' centres, the inverse effective masses along the normal and the tangents, the friction coefficients
		pod::Vector3f rA = {}, rB = {};
		float inverseMassNormal = 0.0f, inverseMassTangent = 0.0f, inverseMassTangent2 = 0.0f;
		float staticFriction = 0.0f, dynamicFriction = 0.0f;
	
		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);
	};

	struct Manifold {
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;
		limen::stl::vector<pod::Contact> points;
		uint32_t primaryContactID = 0;
	};

	struct Constraint {
		pod::ConstraintType type = {};
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;
		// what made it, woken as it breaks or goes with a body (limen::physics::constraintOf finds it by this)
		limen::Object* owner = NULL;
		// breaks once a step's load passes either, N and N m (0: never); broken, it is no longer solved and waits for its owner to take it out
		float breakForce = 0.0f, breakTorque = 0.0f;
		bool broken = false;
		bool collide = false; // the two it holds still meet

		union {
			pod::BallSocket ballSocket;
			pod::Hinge hinge;
			pod::ConeTwist coneTwist;
			pod::Ragdoll ragdoll;
			pod::Slider slider;
			pod::Distance distance;
			pod::Weld weld;
			pod::Spring spring;
			pod::Pin pin;
		};
		pod::Motor motor;
	};

	struct SolverBodyContext {
		float invM = 0;
		pod::Matrix3f invI = {};
	};

	struct JacobianRow {
		pod::Vector3f rA;
		pod::Vector3f rB;
		pod::Vector3f n;
	};

	struct AcousticBounce {
		bool valid = false;
		float totalDistance = 0.0f;
		float retainedEnergy = 1.0f;
		pod::Vector3f hitPoint;
	};
}

namespace pod {
	struct RayQuery {
		bool hit = false;
		const pod::PhysicsBody* body = NULL;
		const pod::PhysicsBody* invoker = NULL;
		pod::Contact contact = { pod::Vector3f{}, pod::Vector3f{}, FLT_MAX };
	};
	
	struct PairState {
		size_t pairKey;
		pod::PhysicsBody* a;
		pod::PhysicsBody* b;
		// last contact of a pair, so asleep pairs keep reporting as touching
		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);

		bool operator<(const PairState& other) const {
			return pairKey < other.pairKey;
		}
	};
}

// Colliders
namespace pod {
	enum class ShapeType {
		AABB,
		OBB,
		SPHERE,
		PLANE,
		CAPSULE,
		TRIANGLE,
		MESH,
		CONVEX_HULL,
	};

	struct MeshBVH {
		pod::BVH* bvh;
		const limen::Mesh* mesh;
		bool ownsBvh;
	};
	typedef MeshBVH ConvexHullBVH;

	typedef uint32_t CollisionMask;
	struct Collider {
		// what it is
		enum CategoryMask : uint32_t {
			CATEGORY_NONE			= 0,
			CATEGORY_STATIC			= 1 << 0,
			CATEGORY_DYNAMIC		= 1 << 1,
			CATEGORY_PLAYER			= 1 << 2,
			CATEGORY_NPC			= 1 << 3,
			CATEGORY_TRIGGER		= 1 << 4,
			CATEGORY_PROJECTILE		= 1 << 5,
			CATEGORY_INTERACTABLE	= 1 << 6,
			CATEGORY_RAGDOLL		= 1 << 7,
			CATEGORY_LOOT			= 1 << 8, // what is in no one's way but a ray meets (a dead body that holds things, searched; a swarm of bugs, shot): no mask collides with it
			CATEGORY_CLIP			= 1 << 9, // what only characters meet (Source's player and NPC clip brushes): nothing else, nor a ray, a shot, a portal
			CATEGORY_GRATE			= 1 << 10, // what is solid to what is solid but lets shots, sight and a portal's shot through (Source's grates: its invisible fills over gaps)
			CATEGORY_CHARACTER		= CATEGORY_PLAYER | CATEGORY_NPC,
			CATEGORY_ALL			= 0xFFFFFFFF
		};
		// what it collides with
		enum CollisionMask : uint32_t {
			MASK_NONE 				= 0,
			MASK_STATIC				= CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_PROJECTILE | CATEGORY_RAGDOLL,
			MASK_DYNAMIC			= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_TRIGGER | CATEGORY_INTERACTABLE | CATEGORY_RAGDOLL | CATEGORY_GRATE,
			MASK_RAGDOLL			= MASK_DYNAMIC,
			MASK_DEBRIS				= CATEGORY_STATIC | CATEGORY_RAGDOLL | CATEGORY_GRATE, // (Source's COLLISION_GROUP_DEBRIS: the world, and ragdolls)
			MASK_PLAYER				= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_NPC | CATEGORY_PROJECTILE | CATEGORY_TRIGGER | CATEGORY_INTERACTABLE | CATEGORY_RAGDOLL | CATEGORY_CLIP | CATEGORY_GRATE,
			MASK_NPC				= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_PROJECTILE | CATEGORY_TRIGGER | CATEGORY_RAGDOLL | CATEGORY_CLIP | CATEGORY_GRATE, // (NPCs meet each other, as Source's)
			MASK_CLIP				= CATEGORY_PLAYER | CATEGORY_NPC,
			MASK_TRIGGER			= CATEGORY_PLAYER | CATEGORY_NPC,
			MASK_PROJECTILE			= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_RAGDOLL | CATEGORY_GRATE,
			MASK_CHARACTER			= MASK_PLAYER | MASK_NPC,
			MASK_ALL				= 0xFFFFFFFF,
			
			MASK_PHYSICAL			= MASK_ALL & ~CATEGORY_TRIGGER & ~CATEGORY_CLIP,
			// what a shot meets: what is there but grates (Source's MASK_SHOT)
			MASK_SHOT				= MASK_PHYSICAL & ~CATEGORY_GRATE,
			// what a portal's shot meets and is put on: what is still of the world, not what moves nor who walks (Source's UTIL_Portal_Trace_Filter:
			// props, turrets, cameras, energy balls and the player passed through)
			MASK_PORTAL				= CATEGORY_STATIC,
		};

		pod::ShapeType type;
		pod::CollisionMask category = Collider::CATEGORY_ALL;
		pod::CollisionMask mask = Collider::MASK_ALL;

		// bodies that share a group (0 is none) collide by categories and masks unless `groupIgnores` has the other's `groupIndex` (0 to 63) bit
		// see limen::physics::setColliderGroup
		uint32_t group = 0;
		uint32_t groupIndex = 0;
		uint64_t groupIgnores = 0;

		// a shape is in its body's units and its transform's scale (impl::getTransform) applies to all of it, as to a mesh's points:
		// a box is scaled along its own axes and then turned, its extents by |scale|; a radius by the largest |scale|, a capsule's `up` as a point is
		// planes and triangles are in the world
		union {
			pod::AABB aabb;
			pod::OBB obb;
			pod::Sphere sphere;
			pod::Plane plane;
			pod::Capsule capsule;
			pod::TriangleWithNormal triangle;
			pod::MeshBVH mesh;
			pod::ConvexHullBVH convexHull;
		};
	};

	// how two contacting materials combine, the later one in the list wins
	enum class CombineMode : uint8_t { AVERAGE, MIN, MULTIPLY, MAX };

	struct PhysicsMaterial {
		float restitution = 0.2f;
		float staticFriction = 0.5f;
		float dynamicFriction = 0.3f;
		float spinningFriction = 0.0f;
		float rollingFriction = 0.0f;
		pod::CombineMode frictionCombine = pod::CombineMode::AVERAGE;
		pod::CombineMode restitutionCombine = pod::CombineMode::MIN; // what it always was here
	};
	
	struct Activity {
		bool awake = true;
		bool grounded = false;
		bool allowSleep = true;
		bool kinematic = false;
		bool frozen = false;
		bool settled = false; // it has had a step (or was woken): what it came inside of is behind it
		bool outside = false; // past its limits as of its last step
		const PhysicsBody* emerging = NULL; // what still it was sent off inside of (a launcher's ball in its barrel): not met until it is out of it
		float frozenInverseMass = 0.0f;
		pod::PhysicsBody* referenceFrame = NULL;
		pod::Vector3f groundNormal = { 0, 1, 0 }; // where it is grounded: the steepest of the ground under it that it stands on (a ramp's, not the floor's at its foot)
		uint16_t constraints = 0;
		float sleepTimer = 0.0f;
		int32_t islandID = -1;
		static constexpr float sleepThreshold = 0.5f; // seconds
		static constexpr float linearSleepEpsilon = 0.2f; // m/s
		static constexpr float angularSleepEpsilon = 0.2f; // rad/s		
	};

	enum class CollisionState {
		ENTER,
		SUSTAIN,
		EXIT
	};

	struct CollisionEvent {
		typedef std::pair<pod::PhysicsBody*, pod::PhysicsBody*> pairs_t;
		typedef limen::stl::vector<pod::CollisionEvent> events_t;
		typedef limen::stl::unordered_map<uint64_t, pod::CollisionEvent::pairs_t> map_t;
		typedef limen::stl::vector<PairState> array_t;

		pod::CollisionState state = {};
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;

		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		float impulse = 0;
		float approach = 0;

		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);
	};

	struct Island {
		bool awake = true;
		limen::stl::vector<uint32_t> indices;
		pod::BVH::pairs_t pairs;

		limen::stl::vector<pod::Manifold> manifolds;
		limen::stl::vector<pod::Constraint*> constraints;
		limen::stl::vector<pod::PairState> active;
		limen::stl::vector<pod::CollisionEvent> events;
		limen::stl::vector<limen::stl::vector<pod::Contact>> spareContacts;
	};
}
	
namespace pod {
	// a volume that is a medium, not a thing: holds up, slows and carries a body in it (water) or can be climbed (ladder)
	// no collision, a body is in it by its bounds; water fills the world's box up to `surface`
	struct Medium {
		enum Kind : uint8_t { NONE = 0, WATER = 1, CLIMB = 2 };
		uint8_t kind = WATER;
		pod::Vector3f min = {}, max = {}; // the box, in the world
		float surface = INFINITY;
		float density = 1000.0f; // WATER: kg / m^3
		float drag = 2.0f;
		float angularDrag = 1.5f; // and of its turning
		pod::Vector3f flow = {};
		pod::Vector3f fog = { 0.04f, 0.16f, 0.18f };
		float fogEnd = 12.0f;
		pod::Vector3f normal = {};
		// CLIMB: where its climber steps off to, the feet's places (Source's info_ladder_dismount): one with them holds its climber until it steps
		// off to one or lets go
		static constexpr uint8_t DISMOUNTS = 8;
		pod::Vector3f dismounts[DISMOUNTS] = {};
		uint8_t dismountCount = 0;
		uint32_t id = 0; // what removeMedium takes
		const void* owner = NULL;
	};
	// what a body is in (up to two at once): submerged fraction, depth of the centre and the water's effect
	struct MediumState {
		uint8_t kind = Medium::NONE;
		float submerged = 0.0f;
		float depth = 0.0f;
		float surface = 0.0f; // WATER: the height of the surface
		pod::Vector3f flow = {};
		pod::Vector3f normal = {}; // CLIMB
		pod::Vector3f centre = {};
		uint32_t id = 0;
	};

	// an opening in what is still that leads to its partner (limen::physics::addPortal): what is behind its plane inside it does not stop a body
	// in it (a lining about the opening holds it to it), and a body whose middle passes the plane leaves by the partner, its place, turn and
	// velocities carried through (limen::physics::through). Its frame: +z out of the surface it is on, +y its up, +x its right
	struct Portal {
		uint32_t id = 0; // what setPortal and removePortal take
		uint32_t partner = 0; // the portal it leads to; none (or one not there): it leads nowhere, and what is behind it stops a body
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
		pod::Vector2f half = { 0.8128f, 1.3716f }; // (m) half its width and height: Portal 1's 64 by 108 units
		bool rectangle = false; // seen through its whole rectangle, else the oval in it (Portal 1's)
		float depth = 2.0f; // (m) how far behind its plane what is in it is let in, and its lining reaches
		// (m/s) a body leaving it while it faces up (within 45 degrees) rises at least this fast: Portal 1's 50 units/s, 225 when it came in by one
		// that faces up too, 300 for a character; and none leaves faster than `fastest` (1000 units/s). 0: none
		float rise = 1.27f, riseBetweenFloors = 5.715f, riseCharacter = 7.62f, fastest = 25.4f;
		const void* owner = NULL;
	};

	// a body that passed a portal (limen::physics::takePortalPasses): its entity's uid, the portal it went into and the one it came out of
	struct PortalPass { size_t uid = 0; uint32_t from = 0, to = 0; };

	struct PhysicsBody {
		limen::physics::World* world = NULL;
		limen::Object* object = NULL;
		pod::Transform<>* transform = NULL;
		pod::PhysicsBody* next = NULL;

		float inverseMass = 0.0f;
		int32_t viewIndex = -1; // -1 means it's not an aliased view

		pod::Vector3f offsetPosition = {};
		pod::Quaternion<> offsetOrientation = { 0, 0, 0, 1 };

		pod::Vector3f velocity = {};
		pod::Vector3f forceAccumulator = {};

		pod::Vector3f angularVelocity = {};
		pod::Vector3f torqueAccumulator = {};

		pod::Vector3f pseudoVelocity = {};
		pod::Vector3f pseudoAngularVelocity = {};

		pod::Vector3f linearFactor = { 1.0f, 1.0f, 1.0f }; // probably better to just have a bitmask for these.......
		pod::Vector3f angularFactor = { 1.0f, 1.0f, 1.0f };
		pod::Vector3f inverseInertiaTensor = { 1, 1, 1 };
		float linearDamping = 0.0f;
		float angularDamping = 0.02f;

		pod::Vector3f gravity = { NAN, NAN, NAN }; // an invalid gravity will fallback to world gravity

		pod::AABB bounds;
		pod::Collider collider;
		pod::PhysicsMaterial material;
		pod::Activity activity;
		pod::MediumState water, ladder;
		// a pose it is driven to (the physics and gravity guns hold what they carry by it: limen::physics::driveTo): each step sets its velocities to close
		// what is left of the way in `arrive` seconds, at most `speed` and `turn`, then solves its contacts as any body's, so it is driven alike at any frame
		// rate and stops against what it meets; gravity is not felt, nor does it sleep
		struct Drive {
			bool active = false;
			pod::Vector3f position = {}; // its transform's, world space
			pod::Quaternion<> orientation = { 0, 0, 0, 1 };
			float arrive = 0.0f; // (s) a step at least
			float speed = 0.0f; // (m/s) 0: any
			float turn = 0.0f; // (rad/s) 0: any
			// held across a portal (Portal's held object on the opposite side): the one on its holder's side it is held through, 0 none; toggled as
			// it or its holder passes one (its holder's passes as last seen: limen::physics::heldThrough)
			uint32_t across = 0, holderPasses = 0;
		} drive;

		// what the entity was last given and holds, in its transform's local space
		struct Pose {
			bool valid = false;
			uint32_t pass = 0;
			pod::Vector3f prevPosition = {}, currPosition = {}, presentedPosition = {};
			pod::Quaternion<> prevOrientation = { 0, 0, 0, 1 }, currOrientation = { 0, 0, 0, 1 }, presentedOrientation = { 0, 0, 0, 1 };
		} pose;

		// the simulation's own world-space transform, so a step needs no flattening
		// sync() reads the entity's, present() writes it
		pod::Transform<> sim;
		bool simTouched = false;
		// a massless body moved between steps by anything but its velocity (its entity's transform written, turned by applyRotation, carried by its
		// parent) moves as one its velocity moves would (impl.cpp, moving()): where its sim was at the end of the last step, the velocity of the move found
		// this step (added to its own while the step solves: what it pushes and carries), its own, and the steps since it last moved
		// A move between frames is gone through over the frame's steps (`target`, while `travelling`), not at once in its first: what rides it is not thrown
		struct Moved {
			bool valid = false;
			uint8_t still = 255;
			pod::Vector3f position = {};
			pod::Quaternion<> orientation = { 0, 0, 0, 1 };
			pod::Vector3f velocity = {}, angularVelocity = {};
			pod::Vector3f ownVelocity = {}, ownAngularVelocity = {};
			bool travelling = false;
			pod::Vector3f targetPosition = {}, fromPosition = {};
			pod::Quaternion<> targetOrientation = { 0, 0, 0, 1 }, fromOrientation = { 0, 0, 0, 1 };
			double targetTime = 0.0, fromTime = 0.0;
		} moved;
		// the world inverse inertia and the centre while an island's velocities are solved (neither moves then), computed once
		// for the island instead of for each contact and iteration (impl::solveIsland); a dynamic body is in one island
		struct Solving {
			bool valid = false;
			pod::Vector3f position = {};
			pod::Matrix3f inverseInertia = {};
		} solving;
		pod::Transform<>* entityTransform = NULL;
		pod::PhysicsBody* owner = NULL;
		size_t spared = 0; // an entity (uid) whose bodies it never meets: a projectile its launcher's (Source's owner, Dark's launcher); 0 none
		bool seeThrough = false; // what an NPC sees through, a shot still meets (Source's windows; Dark's objects but doors and AI_BlkVis ones)
		// moved by its own velocity alone: to what moves and meets it (the player, a thrown prop) it is as heavy as the world, stopping it or pushing
		// it and never pushed (Source's NPCs' shadow bodies); two steady ones push each other as any two bodies (impl::Steadied)
		bool steady = false;
		// how far from the world's origin along an axis, and how fast along one, it may go before it is out of the world (Source's IsInWorld: 16384
		// units, 2000 a second), metres and metres a second; 0 no bound. Out, its entity is woken (activity.outside)
		pod::Vector2f limits = {};
		pod::PhysicsBody* parent = NULL;
		const pod::Transform<>* parentSeen = NULL;
		uint32_t parentRevision = 0; // World::bodiesRevision at that lookup
		// the opening it is in (pod::Portal::id, each step), none: 0. What passing portals turned it that its orientation does not show (one that
		// does not tilt keeps its up: the rest), for what looks out of it (the player's eye) to take and set back; the times it passed one;
		// passed this fixed step: its pose is not drawn between where it was and where it is (impl.cpp capture)
		uint32_t portal = 0;
		pod::Quaternion<> portalTurn = { 0, 0, 0, 1 };
		uint32_t portalPasses = 0;
		uint32_t portalFrom = 0, portalTo = 0; // the last it went into and the one it came out of
		bool portalCut = false;
	};
}

// Settings
namespace pod {
	struct PhysicsSettings {
		bool warmupSolver = true; // cache manifold data to warm up the solver
		bool blockContactSolver = true; // use BlockNxN solvers (where N = number of contacts for a manifold)
		bool resolveBlockContact = true; // attempts to resolve an invalid BlockNxN solve with an BlockN-1xN-1 solve
		bool useGjk = false; // currently don't have a way to broadphase mesh => narrowphase tri via GJK
		
		bool async = false;
		bool interpolate = true;
		float timestep = 1.0f / 60.0f; // timestep for fixed step ticks
		bool fixedStep = true; // run physics simulation with a fixed delta time (with accumulation), rather than rely on actual engine deltatime
		uint32_t substeps = 4; // number of substeps per frame tick
		uint32_t maxSteps = 0; // fixed steps a frame at most (0: as many as the time asks): past it the world runs slower than real time, not a frame slower for each step it caught up
		float restitutionThreshold = 1.0f;
		float startAsleepInside = 0.02f; // (m) a body that comes this far inside something still starts asleep, where it was put (0: never)
		uint32_t reserveCount = 32; // amount of elements to reserve for vectors used in this system, to-do: have it tie to a memory pool allocator

		uint32_t broadphaseBvhCapacity = 1; // number of bodies per leaf node
		uint32_t meshBvhCapacity = 1; // number of triangles per leaf node


		// additionally flattens a BVH for linear iteration, rather than a recursive / stack-based traversal
		bool flattenBvhBodies = true;
		bool flattenBvhMeshes = true;
		
		// use surface area heuristics for building the BVH, rather than naive splits
		bool useBvhSahBodies = true;
		bool useBvhSahMeshes = true;

		bool useSplitBvhs = true; // creates separate BVHs for static / dynamic objects

		// to-do: find possibly better values for this
		uint32_t solverIterations = 10;
		bool ngsPositionSolver = false;
		float baumgarteCorrectionPercent = 0.2f;
		float baumgarteCorrectionSlop = 0.005f;
		float maxLinearCorrection = 0.2f;
		float maxAngularCorrection = 0.1f;
		
		float contactCFM = 1e-3f;
		float jointCFM = 1e-4f;

		limen::stl::unordered_map<size_t, pod::Manifold> manifoldsCache;
		uint32_t manifoldCacheLifetime = 0; // 0 = derive from current settings

		uint32_t frameCounter = 0;

		// to-do: tweak this to not be annoying
		pod::BVH::UpdatePolicy bvhUpdatePolicy = {
			// triggers a refit
			.displacementThreshold = 0.25f,
			// triggers a rebuild
			.overlapThreshold = 2.0f,
			.dirtyRatioThreshold = 0.3,
			.maxFramesBeforeRebuild = 60,
		};

		float groundedThreshold = 0.7f; // threshold before marking a body as grounded

		struct {
			pod::CollisionMask mask = pod::Collider::CATEGORY_NONE; // draws wireframe of collision bodies
			bool contacts = false;
			bool constraints = false;
			bool rays = false;
			bool depthTest = true;
		} debugDraw;
	};

}

namespace limen {
	namespace physics {
		// the bodies and the world they move in, the lock and derived caches that go with it
		class LIMEN_API World {
		public:
			limen::stl::vector<pod::PhysicsBody*> bodies;
		limen::stl::vector<pod::Constraint*> constraints;
	
		float timeAccumulator = 0.0f;
		uint32_t stepsLeft = 1; // the frame's steps still to go, this one too
		// the simulation's time at its last step's end, and the time the entities' places are of (the frames' time, which the steps follow a step
		// behind at most): a massless body its entity moves goes from its last place to its new one between their times (PhysicsBody::Moved)
		double time = 0.0, frameTime = 0.0;
		pod::Vector3f gravity = { 0, -9.81f, 0 };
		pod::BVH dynamicBvh;
		pod::BVH staticBvh;

		pod::CollisionEvent::events_t collisionEvents;
		pod::CollisionEvent::array_t activeCollisions;
		pod::CollisionEvent::array_t previousCollisions;

		// collision events by body, built on first ask after a change (`mutable`): scripts ask every frame
		struct EventIndex {
			std::mutex mutex;
			std::atomic<bool> valid{ false };
			const pod::CollisionEvent* data = NULL; // what it was built from
			size_t size = 0;
			limen::stl::vector<std::pair<const pod::PhysicsBody*, uint32_t>> entries;
			EventIndex() = default;
			EventIndex( const EventIndex& ) {}
			EventIndex& operator=( const EventIndex& ) { valid = false; return *this; }
		};
		mutable EventIndex eventIndex;

		struct BodyIndex {
			limen::stl::unordered_map<const pod::Transform<>*, pod::PhysicsBody*> map;
			uint32_t revision = (uint32_t) -1;
			BodyIndex() = default;
			BodyIndex( const BodyIndex& ) {}
			BodyIndex& operator=( const BodyIndex& ) { map.clear(); revision = (uint32_t) -1; return *this; }
		};
		BodyIndex bodyIndex;
		uint32_t bodiesRevision = 0;
		uint32_t bodiesRemoved = 0; // bodies taken away: each moves those after it down a place (a BVH built before has other bodies' indices)

		// media the bodies are in, locked because loads change it while the step reads it
		struct Media {
			std::mutex mutex;
			limen::stl::vector<pod::Medium> list;
			uint32_t next = 1;
			Media() = default;
			Media( const Media& other ) : list( other.list ), next( other.next ) {} // a world is copied into its component
			Media& operator=( const Media& other ) { list = other.list; next = other.next; return *this; }
		};
		Media media;

		// portals (pod::Portal), locked as the media are; `count` for what asks often and finds none
		struct Portals {
			std::mutex mutex;
			limen::stl::vector<pod::Portal> list;
			uint32_t next = 1;
			std::atomic<uint32_t> count{ 0 };
			bool inUse = false; // (the step's: a body may still be in one)
			limen::stl::vector<pod::PortalPass> passes; // since they were last taken
			limen::stl::vector<pod::PortalPass> inside; // who is in an opening that leads (as of the last step): its uid, the opening and its partner
			Portals() = default;
			Portals( const Portals& other ) : list( other.list ), next( other.next ), count( other.count.load() ) {}
			Portals& operator=( const Portals& other ) { list = other.list; next = other.next; count = other.count.load(); return *this; }
		};
		Portals portals;
	};
	}
}

namespace limen {
	namespace physics {
		typedef pod::Math::num_t num_t;
		namespace time = limen::time::simulation;

		//extern LIMEN_API limen::physics::World world;
		extern LIMEN_API pod::PhysicsSettings settings;
	}
}