#pragma once

// a model's skeleton and pose on its root entity: joints are the nodes skins and clips move plus their ancestors, parents first
#include <limen/config.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/rig.h>
#include <limen/utils/memory/queue.h>

#include <limits>

namespace limen {
	struct LIMEN_API Animator {
		struct Joint {
			int32_t node = -1; // skins' joints and channels name nodes
			int32_t parent = -1; // always before it, -1 none
			limen::stl::string name;
			pod::Transform<> rest, pose; // local
			pod::Matrix4f world; // graph space, computed once a pass
			uint32_t worldPass = 0;
			pod::Transform<> given, held; // set on its entity by the editor or a script
			bool giving = false, holding = false;
			uint8_t asks = 0; // limen::animator::Ask: what keeps a bone's entity
			pod::Quaternion<> unturned = { 0, 0, 0, 1 }, turned = { 0, 0, 0, 1 }; // its pose before its turn (`turns`), and after
			pod::Vector3f unmoved = {}, moved = {}; // and before its move (`moves`), and after
			limen::stl::vector<size_t> anchored; // entities placed under it by an anchor, by uid: ANCHOR is asked while there are any
		};
		limen::stl::vector<Joint> joints;
		limen::stl::vector<int32_t> jointOf; // by node, -1 not a joint
		// sent: the object a posed skin's joints were last given to, 0 to give them again
		struct Skinned { int32_t joint = -1, skin = -1; limen::renderer::ObjectId sent = 0; };
		limen::stl::vector<Skinned> skinned;
		uint32_t pass = 1;

		// queued clips by resource key; `time` is the clip `timed`'s; `blend.a` 0..1 fades from the previous pose, below 0 none
		// players: clips on one skin each, each at its own time
		limen::stl::queue<limen::stl::string> sequence;
		bool loop = true;
		bool hold = false; // the last clip queued, done, stays at its end (a door left open), see play
		limen::stl::string then; // the clip it loops once the queue comes to it (what a one-shot returns to), see play
		float speed = 1, time = 0;
		limen::stl::string timed;
		struct {
			float a = -std::numeric_limits<float>::max();
			float speed = 1 / 0.125f;
			limen::stl::unordered_map<int32_t, std::pair<pod::Transform<>, pod::Transform<>>> map;
		} blend;
		struct Player { limen::stl::string name; int32_t skin = -1; float speed = 1, time = 0; bool loop = true; limen::stl::string then; }; // then: what it loops once a one-off ends (keyed)
		limen::stl::vector<Player> players;
		// clips laid over all else at their own time, once (a gesture: Source's additive layers), each faded in and out
		struct Overlay { limen::stl::string name; float time = 0, speed = 1; };
		limen::stl::vector<Overlay> overlays;

		// rig, ragdoll and startup animation from the description's graph.* keys, set through the root
		struct LIMEN_API Rigging {
			// what it plays from the start; clips over whatever plays, always (Source's autoplay sequences: its head and spine turned by parameters)
			struct { limen::stl::string animation = ""; float speed = 1.0f; limen::stl::vector<limen::stl::string> layers; } animations;
			limen::stl::vector<pod::rig::Chain> ik;
			limen::stl::vector<pod::rig::Spring> springs;
			limen::stl::vector<pod::rig::Group> springChains;
			limen::stl::vector<pod::rig::Collider> colliders;
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<pod::rig::Rule>> rules;
			pod::rig::Ground ground;
			pod::rig::Ragdoll ragdoll;
			struct { bool ragdoll = false; } physics; // skinned meshed nodes get ragdoll bodies
			limen::stl::vector<limen::stl::string> followers; // bones with a body of their ragdoll solid that only the animation moves
			enum Changes : uint32_t { ANIMATE = 1, RAGDOLL = 2 }; // other changes rebuild the rig
			static const limen::property::Table& properties();
		} rigging;
		pod::Rig rig; // built from `rigging` by name, rebuilt when stale
		// a node's pose turned by this after its clips each pass, in its parent's space (an aim: Source's pose parameters, Dark's rotating joints);
		// and moved by this (Dark's sliding joints: a turret popping up)
		limen::stl::unordered_map<int32_t, pod::Quaternion<>> turns;
		// what its clips' grids are weighed by, by name (Source's pose parameters: aim_yaw, aim_pitch, move_yaw), see limen::animator::setParameter
		limen::stl::unordered_map<limen::stl::string, float> parameters;
		limen::stl::unordered_map<int32_t, pod::Vector3f> moves;
		bool ragdolled = false; // joints follow their bodies
	};

	// a scene component: roots with an Animator, animated in one phase after behaviours and I/O, before the late phase
	// listed as an instance enters, cleared to NULL on unload or release and dropped next tick
	struct LIMEN_API Animators {
		limen::stl::vector<limen::Object*> roots;
	};

	namespace animator {
		// in the Animators of the root's holder
		void LIMEN_API list( limen::Object& root );
		void LIMEN_API unlist( limen::Object& root );
		// entities reading bone entities see last tick's pose, draws get this tick's; frozen roots and players on frozen nodes wait
		void LIMEN_API tick( limen::Component& holder, float delta );
		// NULL if none
		Animator* LIMEN_API of( limen::Object& root );
		// rebuilt from the model's skinned meshes, skins and clips, posed as their nodes are; NULL if none
		Animator* LIMEN_API build( limen::Object& root );
		// NULL if not a joint; add makes one of the node and its ancestors, at rest
		Animator::Joint* LIMEN_API jointOf( Animator*, int32_t node );
		Animator::Joint* LIMEN_API add( const limen::graph::Model&, Animator&, int32_t node );
		// not a joint: a scratch transform
		pod::Transform<>& LIMEN_API pose( Animator*, int32_t node );
		// graph space, cached per pass; not a joint: identity
		pod::Matrix4f LIMEN_API world( Animator*, int32_t node );
		// invalidates cached worlds
		void LIMEN_API next( Animator& );

		// a bone (Model::bones: a skin joint with no mesh, only its name and place described, only bones under it) has an entity only
		// while something is on it: a ragdoll body, the editor's handle, an entity anchored to it; the Animator poses the rest
		enum Ask : uint8_t { BODY = 1, EDITOR = 2, ANCHOR = 4 };
		// by node: the model's bones, under its root
		limen::stl::vector<uint8_t> LIMEN_API bonesOf( const limen::graph::Model&, const limen::graph::Resources& );
		// a bone made no entity as its instance is: nothing in its subtree is asked for, held or moved by a delta
		bool LIMEN_API bare( const limen::Object& root, int32_t node );
		// the node's entity; a bone's made where it has none, under its parent's (made first), at its pose; NULL: none and not a bone, or away
		limen::Object* LIMEN_API attach( limen::Object& root, int32_t node, uint8_t ask );
		// `ask` no longer keeps it: a bone's entity goes, and those above it made for it, once nothing keeps them (an ask, a hold, a body,
		// a child, a delta); its node stays the instance's, made again when asked
		void LIMEN_API detach( limen::Object& root, int32_t node, uint8_t ask );
		// a bone's entity for an entity a description anchors to it, kept until the last such goes; NULL: not a bone, or no Animator yet
		limen::Object* LIMEN_API anchor( limen::Object& root, int32_t node, limen::Object& anchored );
		// each node entity of an instance whose layers anchor it to a bone with no entity: placed under the bone's, made for it (as it enters,
		// once its Animator can pose the bone)
		void LIMEN_API anchorAll( limen::Object& root );
		// world space: its entity's, else its pose under the nearest joint above it that has one, else under the root
		pod::Matrix4f LIMEN_API worldOf( limen::Object& root, int32_t node );

		// a root's pass, run by tick: the queued clip or its blend, the players, holds, the rig, bone poses to joint entities, the skins' joints
		void LIMEN_API update( limen::Object& root, float );
		// blends from the current pose into the queued clip as it plays from its start (the pose left fading out: Source's sequence transitions,
		// Dark's motion blends), or to rest with none queued
		void LIMEN_API override( limen::Object& root );
		// queues a clip by name, the model's key put before it; `immediate` drops what was queued
		void LIMEN_API animate( limen::Object& root, const limen::stl::string&, float = 1, bool = true );
		// a clip from its start now, even one playing (a gun's shot again): once, then `then` looping (none: to rest, or held at its end where `hold`;
		// itself: it loops); `blended` from the pose before, else at once; `from` seconds into it (past its end its end: a record's door left open);
		// false when it has no such clip
		bool LIMEN_API play( limen::Object& root, const limen::stl::string& clip, const limen::stl::string& then = "", float speed = 1, bool blended = false, bool hold = false, float from = 0 );
		// what comes after the clip played once that plays now, in place of what `play` was told: `then` looping (none: held at its end where `hold`,
		// else to rest); false when nothing plays once
		bool LIMEN_API follow( limen::Object& root, const limen::stl::string& then, bool hold = true );
		// a clip on one skin, in place of what plays there: from `time` (seconds, past its end its end), once held at its end or looping; false when it has no such clip
		bool LIMEN_API playOn( limen::Object& root, int32_t skin, const limen::stl::string& clip, bool loop = false, float time = 0, const limen::stl::string& then = "" );
		// what a skin's clip played once goes on to looping once it ends, in place of what it was told; false when none plays there once (or it is done)
		bool LIMEN_API followOn( limen::Object& root, int32_t skin, const limen::stl::string& then );
		// seconds a clip of it lasts, 0 none such
		float LIMEN_API length( limen::Object& root, const limen::stl::string& clip );
		// a clip laid over what plays, once (a gesture); false: no such clip
		bool LIMEN_API overlay( limen::Object& root, const limen::stl::string& clip, float speed = 1 );
		// where a clip has moved what plays it `time` seconds in (pod::Animation::motion: x, y, z in its model's space, w its turn); false: it moves none
		bool LIMEN_API motionOf( limen::Object& root, const limen::stl::string& clip, float time, pod::Vector4f& at );
		// a parameter its clips' grids are weighed by (Source's pose parameters), posing them so from its next pass; unset: 0
		void LIMEN_API setParameter( limen::Object& root, const limen::stl::string& name, float value );
		float LIMEN_API parameter( limen::Object& root, const limen::stl::string& name );
		// a joint held at its entity's transform returns to the animation
		bool LIMEN_API letGo( limen::Object& entity );
		// whether a joint's entity holds its bone where it was put
		bool LIMEN_API holding( limen::Object& entity );

		// solve ik chains and spring bones after the animation
		void LIMEN_API solveRig( limen::Object& root, float delta );
		// asks a chain to put its end at a place in the world until released, `weight` 0-1 from the animation's pose
		// false if the instance has no chain of that name
		bool LIMEN_API ikTarget( limen::Object& root, const limen::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool LIMEN_API ikRotation( limen::Object& root, const limen::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool LIMEN_API ikRelease( limen::Object& root, const limen::stl::string& chain = "" ); // no name: all of them
		// same for a ragdoll: the end of the chain is pulled to a world place softly
		bool LIMEN_API ragdollPin( limen::Object& root, const limen::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool LIMEN_API ragdollRelease( limen::Object& root, const limen::stl::string& chain = "" );

		limen::stl::vector<pod::Bone> LIMEN_API collectBones( limen::Object& root, const pod::Node& node );
		limen::stl::vector<pod::OBB> LIMEN_API obbFromSkin( limen::Object& root, const pod::Node& node );
		// gives a skinned meshed node's joints bodies; `start`: posed first in the ragdoll's start animation, on load
		void LIMEN_API rigRagdoll( limen::Object& root, const pod::Node& node, bool start = true );
		// the bones `graph.followers` names each a body of no mass of its ragdoll solid (graph.ragdoll.bodies' hull), moved as the animation moves
		// the bone, pushing what it meets (Source's bone followers: a prop's animated parts solid); as its instance enters
		void LIMEN_API rigFollowers( limen::Object& root );
		// on: ragdolls the skinned meshed nodes from their current pose; off: removes the bodies and returns the joints to the animation
		// no change when already so; set through `graph.physics.ragdoll`
		void LIMEN_API ragdoll( limen::Object& root, bool on );
	}
}
