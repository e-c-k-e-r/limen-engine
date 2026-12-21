#pragma once

// a model's skeleton and pose on its root entity: joints are the nodes skins and clips move plus their ancestors, parents first
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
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
	}
}
