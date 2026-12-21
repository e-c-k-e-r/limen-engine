#pragma once

// a model's skeleton and pose on its root entity: joints are the nodes skins and clips move plus their ancestors, parents first
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/rig.h>
#include <uf/utils/memory/queue.h>

#include <limits>

namespace uf {
	struct UF_API Animator {
		struct Joint {
			int32_t node = -1; // skins' joints and channels name nodes
			int32_t parent = -1; // always before it, -1 none
			uf::stl::string name;
			pod::Transform<> rest, pose; // local
			pod::Matrix4f world; // graph space, computed once a pass
			uint32_t worldPass = 0;
			pod::Transform<> given, held; // set on its entity by the editor or a script
			bool giving = false, holding = false;
			uint8_t asks = 0; // uf::animator::Ask: what keeps a bone's entity
			uf::stl::vector<size_t> anchored; // entities placed under it by an anchor, by uid: ANCHOR is asked while there are any
		};
		uf::stl::vector<Joint> joints;
		uf::stl::vector<int32_t> jointOf; // by node, -1 not a joint
		// sent: the object a posed skin's joints were last given to, 0 to give them again
		struct Skinned { int32_t joint = -1, skin = -1; uf::renderer::ObjectId sent = 0; };
		uf::stl::vector<Skinned> skinned;
		uint32_t pass = 1;

		// queued clips by resource key; `time` is the clip `timed`'s; `blend.a` 0..1 fades from the previous pose, below 0 none
		// players: clips on one skin each, each at its own time
		uf::stl::queue<uf::stl::string> sequence;
		bool loop = true;
		float speed = 1, time = 0;
		uf::stl::string timed;
		struct {
			float a = -std::numeric_limits<float>::max();
			float speed = 1 / 0.125f;
			uf::stl::unordered_map<int32_t, std::pair<pod::Transform<>, pod::Transform<>>> map;
		} blend;
		struct Player { uf::stl::string name; int32_t skin = -1; float speed = 1, time = 0; bool loop = true; };
		uf::stl::vector<Player> players;

		// rig, ragdoll and startup animation from the description's graph.* keys, set through the root
		struct UF_API Rigging {
			struct { uf::stl::string animation = ""; float speed = 1.0f; } animations;
			uf::stl::vector<pod::rig::Chain> ik;
			uf::stl::vector<pod::rig::Spring> springs;
			uf::stl::vector<pod::rig::Group> springChains;
			uf::stl::vector<pod::rig::Collider> colliders;
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::rig::Rule>> rules;
			pod::rig::Ground ground;
			pod::rig::Ragdoll ragdoll;
			struct { bool ragdoll = false; } physics; // skinned meshed nodes get ragdoll bodies
			enum Changes : uint32_t { ANIMATE = 1, RAGDOLL = 2 }; // other changes rebuild the rig
			static const uf::property::Table& properties();
		} rigging;
		pod::Rig rig; // built from `rigging` by name, rebuilt when stale
		bool ragdolled = false; // joints follow their bodies
	};

	// a scene component: roots with an Animator, animated in one phase after behaviours and I/O, before the late phase
	// listed as an instance enters, cleared to NULL on unload or release and dropped next tick
	struct UF_API Animators {
		uf::stl::vector<uf::Object*> roots;
	};

	namespace animator {
		// in the Animators of the root's holder
		void UF_API list( uf::Object& root );
		void UF_API unlist( uf::Object& root );
		// entities reading bone entities see last tick's pose, draws get this tick's; frozen roots and players on frozen nodes wait
		void UF_API tick( uf::Component& holder, float delta );
		// NULL if none
		Animator* UF_API of( uf::Object& root );
		// rebuilt from the model's skinned meshes, skins and clips, posed as their nodes are; NULL if none
		Animator* UF_API build( uf::Object& root );
		// NULL if not a joint; add makes one of the node and its ancestors, at rest
		Animator::Joint* UF_API jointOf( Animator*, int32_t node );
		Animator::Joint* UF_API add( const uf::graph::Model&, Animator&, int32_t node );
		// not a joint: a scratch transform
		pod::Transform<>& UF_API pose( Animator*, int32_t node );
		// graph space, cached per pass; not a joint: identity
		pod::Matrix4f UF_API world( Animator*, int32_t node );
		// invalidates cached worlds
		void UF_API next( Animator& );

		// a bone (Model::bones: a skin joint with no mesh, only its name and place described, only bones under it) has an entity only
		// while something is on it: a ragdoll body, the editor's handle, an entity anchored to it; the Animator poses the rest
		enum Ask : uint8_t { BODY = 1, EDITOR = 2, ANCHOR = 4 };
		// by node: the model's bones, under its root
		uf::stl::vector<uint8_t> UF_API bonesOf( const uf::graph::Model&, const uf::graph::Resources& );
		// a bone made no entity as its instance is: nothing in its subtree is asked for, held or moved by a delta
		bool UF_API bare( const uf::Object& root, int32_t node );
		// the node's entity; a bone's made where it has none, under its parent's (made first), at its pose; NULL: none and not a bone, or away
		uf::Object* UF_API attach( uf::Object& root, int32_t node, uint8_t ask );
		// `ask` no longer keeps it: a bone's entity goes, and those above it made for it, once nothing keeps them (an ask, a hold, a body,
		// a child, a delta); its node stays the instance's, made again when asked
		void UF_API detach( uf::Object& root, int32_t node, uint8_t ask );
		// a bone's entity for an entity a description anchors to it, kept until the last such goes; NULL: not a bone, or no Animator yet
		uf::Object* UF_API anchor( uf::Object& root, int32_t node, uf::Object& anchored );
		// each node entity of an instance whose layers anchor it to a bone with no entity: placed under the bone's, made for it (as it enters,
		// once its Animator can pose the bone)
		void UF_API anchorAll( uf::Object& root );
		// world space: its entity's, else its pose under the nearest joint above it that has one, else under the root
		pod::Matrix4f UF_API worldOf( uf::Object& root, int32_t node );

		// a root's pass, run by tick: the queued clip or its blend, the players, holds, the rig, bone poses to joint entities, the skins' joints
		void UF_API update( uf::Object& root, float );
		// blends from the current pose to the queued clip's first frame, or to rest with none queued
		void UF_API override( uf::Object& root );
		// queues a clip by name, the model's key put before it; `immediate` drops what was queued
		void UF_API animate( uf::Object& root, const uf::stl::string&, float = 1, bool = true );
		// a joint held at its entity's transform returns to the animation
		bool UF_API letGo( uf::Object& entity );
		// whether a joint's entity holds its bone where it was put
		bool UF_API holding( uf::Object& entity );

		// solve ik chains and spring bones after the animation
		void UF_API solveRig( uf::Object& root, float delta );
		// asks a chain to put its end at a place in the world until released, `weight` 0-1 from the animation's pose
		// false if the instance has no chain of that name
		bool UF_API ikTarget( uf::Object& root, const uf::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool UF_API ikRotation( uf::Object& root, const uf::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool UF_API ikRelease( uf::Object& root, const uf::stl::string& chain = "" ); // no name: all of them
		// same for a ragdoll: the end of the chain is pulled to a world place softly
		bool UF_API ragdollPin( uf::Object& root, const uf::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool UF_API ragdollRelease( uf::Object& root, const uf::stl::string& chain = "" );

		uf::stl::vector<pod::Bone> UF_API collectBones( uf::Object& root, const pod::Node& node );
		uf::stl::vector<pod::OBB> UF_API obbFromSkin( uf::Object& root, const pod::Node& node );
		// gives a skinned meshed node's joints bodies; `start`: posed first in the ragdoll's start animation, on load
		void UF_API rigRagdoll( uf::Object& root, const pod::Node& node, bool start = true );
		// on: ragdolls the skinned meshed nodes from their current pose; off: removes the bodies and returns the joints to the animation
		// no change when already so; set through `graph.physics.ragdoll`
		void UF_API ragdoll( uf::Object& root, bool on );
	}
}
