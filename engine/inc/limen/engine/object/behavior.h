#pragma once

#include <limen/config.h>
#include <limen/ext/json/json.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/behavior/behavior.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/hook/hook.h>
#include <limen/engine/property/property.h>

namespace pod { struct PhysicsBody; }
namespace limen {
	namespace ObjectBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		LIMEN_BEHAVIOR_DEFINE_TRAITS();
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS();
		// what a property change rebuilds, see limen::property
		enum Changes : uint32_t { BODY = 1, MEDIA = 2, WAKE = 4, STILL = 8, COLLIDES = 16 }; // its body, its volumes, its tick: what it follows and its file checks; its body held still or let move; meeting nothing or as made
		// a body's shape, `physics.type`; NONE: no body
		enum Shape : uint8_t { NONE, OBB, AABB, PLANE, SPHERE, CAPSULE, MESH, HULL };
		// a volume it is, `medium` one or a list: buoyant, dragging water or a ladder, a world-space box; see pod::Medium
		struct LIMEN_API Medium {
			uint8_t kind = 1; // pod::Medium::Kind: 1 water, 2 ladder
			pod::Vector3f min = {}, max = {};
			float surface = NAN; // the water's top; unset: the box's
			float density = 1000.0f; // kg / m^3
			float drag = 2.0f, angularDrag = 1.5f;
			pod::Vector3f flow = {};
			pod::Vector3f fog = { 0.04f, 0.16f, 0.18f }; // fog colour seen from inside
			float fogEnd = 12.0f;
			pod::Vector3f normal = {}; // a ladder's face, outwards
			limen::stl::vector<pod::Vector3f> dismounts; // a ladder's: where its climber steps off to, the feet's places (pod::Medium::dismounts)
			static const limen::property::Table& properties();
		};
		// its body from metadata `physics`, built by initialize; a sizeless box on an entity loading its own model waits for GraphBehavior to fit it
		void LIMEN_API body( limen::Object& );
		void LIMEN_API rebody( limen::Object& ); // rebuilt from the current metadata
		void LIMEN_API media( limen::Object& ); // its volumes, from metadata `medium`
		bool LIMEN_API fitsItsModel( limen::Object& );
		LIMEN_BEHAVIOR_DEFINE_STATE(
			// its body per `physics`; unset fields take the physics defaults of pod::PhysicsBody and pod::PhysicsMaterial
			struct Physics {
				uint8_t type = NONE; // Shape
				float mass = 0.0f; // 0: static
				bool modelMass = false; // the model's mass when it has one, a Source model's: GraphBehavior
				bool recenter = false; // a box about its origin, ignoring its centre
				pod::Vector3f offset = {}; // body offset from the entity
				pod::Vector3f center = { NAN, NAN, NAN }, extent = { NAN, NAN, NAN }; // an OBB's; unset: the model's, else half a metre
				pod::Vector3f min = { NAN, NAN, NAN }, max = { NAN, NAN, NAN }; // an AABB's, likewise
				pod::Vector3f direction = {}; float distance = 0.0f; // a plane's
				float radius = 0.0f; // a sphere's or a capsule's
				pod::Vector3f up = { 0, 1, 0 }; float height = 0.0f; // a capsule's axis; with a height, up is scaled to half of it
				pod::Vector3f gravity = { NAN, NAN, NAN }; // unset: the world's
				limen::stl::string category = "", mask = ""; // unset: static or dynamic by mass
				pod::Vector3f velocity = {}, angularVelocity = {};
				bool inertia = true; // it rotates
				pod::Vector3f linearFactor = { 1, 1, 1 }, angularFactor = { 1, 1, 1 };
				bool allowSleep = true;
				bool asleep = false; // it starts asleep where it is put, until something that moves wakes it (Source's Start Asleep)
				bool still = false; // held where it is with its mass, as the physics gun freezes, until let move (Source's Motion Disabled, EnableMotion)
				bool collides = true; // off: its body meets nothing, nothing meets it (Source's DisableCollision: an elevator's opened doors)
				bool seeThrough = false; // NPCs see what is behind it, though it stops what moves and is shot (glass: Source's CONTENTS_WINDOW)
				bool steady = false; // what moves and meets it never pushes it (Source's NPCs: the player can't shove them), pod::PhysicsBody::steady
				float friction = 0.5f, dynamicFriction = 0.3f, rollingFriction = 0.0f, spinningFriction = 0.0f, restitution = 0.2f;
				uint8_t frictionCombine = 0, restitutionCombine = 1; // pod::CombineMode: average, min, multiply, max
				float linearDamping = 0.0f, angularDamping = 0.02f;
				pod::Vector2f limits = {}; // how far from the world's origin along an axis, and how fast along one, before it is out of the world (OnOutOfWorld)
			} physics;
			bool outside = false; // (runtime) told it is out of the world, until it is back
			limen::stl::vector<Medium> medium;
			bool holdable = false; // the player can carry it: a light, moving prop
			// how it is carried (Source's preferred carry angles): `turn` its turn to the holder's facing (unset: its own as taken, aligned); `upright` (a
			// floor turret's) taken not upright, it faces where the holder looks, level while that is down
			struct { pod::Quaternion<> turn = { NAN, NAN, NAN, NAN }; bool upright = false; } carried;
			struct { bool persist = false; } region; // survives its region's release
		#if !LIMEN_ENV_DREAMCAST
			struct { pod::Vector3f albedo = { NAN, NAN, NAN }; } gi; // its colour to the GI as a moving body; unset: grey
		#endif
			// a hook called later, by its name or its hash; its payload a copy, none a notification
			struct Queued {
				limen::stl::string name = "";
				size_t hash = 0;
				double timeout = 0;

				pod::Hook::userdata_t userdata{};
			};
			struct {
				limen::stl::unordered_map<limen::hook::name_t, limen::stl::vector<size_t>> bound;
				// of those, the names said to everyone (without its uid): muted while it is out of the scene, limen::Object::mute
				limen::stl::unordered_set<limen::hook::name_t> global;
				bool muted = false;
				limen::stl::vector<Queued> queue;
			} hooks;
			struct {
				limen::stl::string root = "";
				limen::stl::string filename = "";
				struct {
					size_t mtime = 0;
					double nextCheck = 0;
					bool enabled = false; // `system.hot reload.enabled`
				} hotReload;

				bool loaded = false;
				struct {
					bool ignore = false;
					size_t progress{};
					size_t total{};
				} load;
				
				bool ignoreGraph = false;
				bool invalid = false;
				bool markedForDeletion = false;
			} system;
			struct {
				pod::Transform<> initial;
				bool trackParent = false; // `system.transform.track` "parent": keeps its offset from its parent
			} transform;
			// components the tick uses, cached as of `revision` rather than looked up every frame
			struct {
				uint32_t revision = (uint32_t) -1;
				bool audioSource = false;
				bool audioEmitter = false;
				bool instance = false; // an instance root: limen::graph::Instance
			} components;
			bool deserialized = false; // its first load reports no changes

			static const limen::property::Table& properties();
		);
		// built by its graph from its mesh or collision model
		inline bool ofItsMesh( const State::Physics& physics ) { return physics.type == MESH || physics.type == HULL; }
		// its physics description, read from its description when not yet initialized: a graph node whose mesh arrived first
		const State::Physics& LIMEN_API physicsOf( limen::Object& );
		void LIMEN_API configure( pod::PhysicsBody&, const State::Physics& ); // applies gravity, material, damping and rotation settings
	}
}