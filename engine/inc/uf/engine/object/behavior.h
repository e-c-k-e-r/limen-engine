#pragma once

#include <uf/config.h>
#include <uf/ext/json/json.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/behavior/behavior.h>

#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/hook/hook.h>
#include <uf/engine/property/property.h>

namespace pod { struct PhysicsBody; }
namespace uf {
	namespace ObjectBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		// what a property change rebuilds, see uf::property
		enum Changes : uint32_t { BODY = 1, MEDIA = 2, WAKE = 4 }; // its body, its volumes, its tick: what it follows and its file checks
		// a body's shape, `physics.type`; NONE: no body
		enum Shape : uint8_t { NONE, OBB, AABB, PLANE, SPHERE, CAPSULE, MESH, HULL };
		// a volume it is, `medium` one or a list: buoyant, dragging water or a ladder, a world-space box; see pod::Medium
		struct Medium {
			uint8_t kind = 1; // pod::Medium::Kind: 1 water, 2 ladder
			pod::Vector3f min = {}, max = {};
			float surface = NAN; // the water's top; unset: the box's
			float density = 1000.0f; // kg / m^3
			float drag = 2.0f, angularDrag = 1.5f;
			pod::Vector3f flow = {};
			pod::Vector3f fog = { 0.04f, 0.16f, 0.18f }; // fog colour seen from inside
			float fogEnd = 12.0f;
			pod::Vector3f normal = {}; // a ladder's face, outwards
			static const uf::property::Table& properties();
		};
		// its body from metadata `physics`, built by initialize; a sizeless box on an entity loading its own model waits for GraphBehavior to fit it
		void UF_API body( uf::Object& );
		void UF_API rebody( uf::Object& ); // rebuilt from the current metadata
		void UF_API media( uf::Object& ); // its volumes, from metadata `medium`
		bool UF_API fitsItsModel( uf::Object& );
		UF_BEHAVIOR_DEFINE_METADATA(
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
				uf::stl::string category = "", mask = ""; // unset: static or dynamic by mass
				pod::Vector3f velocity = {}, angularVelocity = {};
				bool inertia = true; // it rotates
				pod::Vector3f linearFactor = { 1, 1, 1 }, angularFactor = { 1, 1, 1 };
				bool allowSleep = true;
				float friction = 0.5f, dynamicFriction = 0.3f, rollingFriction = 0.0f, spinningFriction = 0.0f, restitution = 0.2f;
				uint8_t frictionCombine = 0, restitutionCombine = 1; // pod::CombineMode: average, min, multiply, max
				float linearDamping = 0.0f, angularDamping = 0.02f;
			} physics;
			uf::stl::vector<Medium> medium;
			bool holdable = false; // the player can carry it: a light, moving prop
			struct { bool persist = false; } region; // survives its region's release
		#if !UF_ENV_DREAMCAST
			struct { pod::Vector3f albedo = { NAN, NAN, NAN }; } gi; // its colour to the GI as a moving body; unset: grey
		#endif
			// a hook called later, by its name or its hash; its payload a copy, none a notification
			struct Queued {
				uf::stl::string name = "";
				size_t hash = 0;
				double timeout = 0;

				pod::Hook::userdata_t userdata{};
			};
			struct {
				uf::stl::unordered_map<uf::hook::name_t, uf::stl::vector<size_t>> bound;
				// of those, the names said to everyone (without its uid): muted while it is out of the scene, uf::Object::mute
				uf::stl::unordered_set<uf::hook::name_t> global;
				bool muted = false;
				uf::stl::vector<Queued> queue;
			} hooks;
			struct {
				uf::stl::string root = "";
				uf::stl::string filename = "";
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
				bool instance = false; // an instance root: uf::graph::Instance
			} components;
			bool deserialized = false; // its first load reports no changes

			static const uf::property::Table& properties();
		);
		// built by its graph from its mesh or collision model
		inline bool ofItsMesh( const Metadata::Physics& physics ) { return physics.type == MESH || physics.type == HULL; }
		// its physics description, read from its description when not yet initialized: a graph node whose mesh arrived first
		const Metadata::Physics& UF_API physicsOf( uf::Object& );
		void UF_API configure( pod::PhysicsBody&, const Metadata::Physics& ); // applies gravity, material, damping and rotation settings
	}
}