#pragma once

// a model's skeleton and pose, on its root entity: the nodes its skins and clips move plus their ancestors (joints), parents first; each one's parent,
// name, rest and pose, its world matrix this pass (graph space), and whether its entity holds it (moved by something else: the editor, a script)
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/memory/queue.h>

#include <limits>

namespace uf {
	struct UF_API Animator {
		struct Joint {
			int32_t node = -1; // its graph node: skins' joints and channels name nodes (jointOf)
			int32_t parent = -1; // its parent's joint, always before it (-1: none)
			uf::stl::string name;
			pod::Transform<> rest, pose; // local
			pod::Matrix4f world; // graph space, made once a pass
			uint32_t made = 0; // the pass `world` is of
			pod::Transform<> given, held; // what its entity was given, and where it holds it
			bool giving = false, holding = false;
		};
		uf::stl::vector<Joint> joints;
		uf::stl::vector<int32_t> jointOf; // by node (-1: not a joint)
		// its skinned nodes: their joint and skin
		struct Skinned { int32_t joint = -1, skin = -1; };
		uf::stl::vector<Skinned> skinned;
		uint32_t pass = 1;

		// clips queued (storage keys), played at its own clock (`timed`: the clip `time` is of), blended into from the pose before (`blend`:
		// a 0..1, below 0 none; per node); clips on one skin each (Dark's creatures), each at its own time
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

		// its rig and ragdoll as its graph's description says them (`graph.ik`, `graph.springs`, `graph.springChains`, `graph.colliders`,
		// `graph.rig.*`, `graph.ragdoll.*`, `graph.physics.ragdoll`) and what it plays on load (`graph.animations.*`): read as it is built, set
		// through its root
		struct UF_API Rigging {
			struct { uf::stl::string animation = ""; float speed = 1.0f; } animations;
			uf::stl::vector<pod::rig::Chain> ik;
			uf::stl::vector<pod::rig::Spring> springs;
			uf::stl::vector<pod::rig::Group> springChains;
			uf::stl::vector<pod::rig::Collider> colliders;
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::rig::Rule>> rules;
			pod::rig::Ground ground;
			pod::rig::Ragdoll ragdoll;
			struct { bool ragdoll = false; } physics; // its skinned, meshed nodes' bodies: a ragdoll
			enum Changes : uint32_t { ANIMATE = 1, RAGDOLL = 2 }; // (plays again, rags or unrags; other changes remake the rig)
			static const uf::property::Table& properties();
		} rigging;
		pod::Rig rig; // made of `rigging` by name (stale: made again)
		bool ragdolled = false; // its joints are its bodies' (uf::graph::rigRagdoll)
	};

	namespace animator {
		// an instance's (on its root; none: NULL)
		Animator* UF_API of( uf::Object& root );
		// made again from its model's skinned meshes, skins and clips, posed as their nodes are; on its root (none: NULL)
		Animator* UF_API build( uf::Object& root );
		// a node's joint (NULL: not one); one made of it and what is above it, at rest as their descriptions place them (what a rig moves is one)
		Animator::Joint* UF_API jointOf( Animator*, int32_t node );
		Animator::Joint* UF_API add( const uf::graph::Model&, Animator&, int32_t node );
		// a node's pose: its joint's (not a joint: a scratch, not kept)
		pod::Transform<>& UF_API pose( Animator*, int32_t node );
		// a node's world matrix this pass (graph space): its joint's, made once a pass (not a joint: identity)
		pod::Matrix4f UF_API world( Animator*, int32_t node );
		// a new pass: worlds are made again
		void UF_API next( Animator& );
	}
}
