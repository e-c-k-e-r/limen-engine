#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/utils/mesh/algorithms.h>
#include "graph_internal.h"
#include <uf/utils/debug/profile.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/constraints.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/ext/xatlas/xatlas.h>

#include <uf/engine/ext.h>
#include <uf/engine/scene/scene.h>

#include <deque>

namespace {
	// lazy load animations if requested
	void loadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );

		if ( storage.animations.map.count(name) == 0 ) return;
		const auto& streams = graph.model->streams.animations;
		const auto found = streams.find( name );
		if ( found == streams.end() ) return;

		auto& animation = storage.animations.map[name];
		const auto& animStream = found->second;


		uf::asset::Read::container_t queue;
		for ( size_t i = 0; i < animation.samplers.size(); ++i ) {
			auto& sampler = animation.samplers[i];
			const auto& stream = animStream.samplers[i];

			if ( !sampler.inputs.empty() ) continue;

			if ( stream.inputs.length > 0 ) {
				sampler.inputs.resize( stream.inputs.length / sizeof(float) );
				uf::asset::read( queue, stream.inputs.filename, stream.inputs.offset, stream.inputs.length, (uint8_t*)(sampler.inputs.data()) );
			}

			if ( stream.outputs.length > 0 ) {
				sampler.outputs.resize( stream.outputs.length / sizeof(pod::Vector4f) );
				uf::asset::read( queue, stream.outputs.filename, stream.outputs.offset, stream.outputs.length, (uint8_t*)(sampler.outputs.data()) );
			}
		}

		uf::asset::processIO( queue );
	}

	// whether an Animator other than this one plays a clip or has it queued (its data, its storage's, is theirs too)
	bool heldElsewhere( const uf::Animator* self, const uf::stl::string& name ) {
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			const auto* animator = entity->getComponentPointer<uf::Animator>();
			if ( !animator || animator == self ) continue;
			for ( const auto& player : animator->players ) if ( player.name == name ) return true;
			for ( auto queued = animator->sequence; !queued.empty(); queued.pop() ) if ( queued.front() == name ) return true; // (a copy: a queue is not walked)
		}
		return false;
	}

	// (kept while another plays it)
	void unloadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		if ( ::heldElsewhere( uf::animator::of( graph ), name ) ) return;
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );

		if ( storage.animations.map.count(name) == 0 ) return;
		auto& animation = storage.animations.map[name];

		for ( auto& sampler : animation.samplers ) {
			sampler.inputs.clear();
			sampler.outputs.clear();
		#if UF_ENV_DREAMCAST
			sampler.inputs.shrink_to_fit();
			sampler.outputs.shrink_to_fit();
		#endif
		}
	}

	// the inverse of its root entity's world (a ragdoll's joints are its bodies', in the world)
	pod::Matrix4f inverseRootOf( const pod::Graph& graph ) {
		if ( !graph.rootEntity || !graph.rootEntity->hasComponent<pod::Transform<>>() ) return uf::matrix::identity();
		return uf::matrix::inverse( uf::transform::model( uf::transform::flatten( graph.rootEntity->getComponent<pod::Transform<>>() ) ) );
	}

	void updateSkin( pod::Graph& graph, uf::Animator& animator, const uf::graph::Instance& instance, const uf::Animator::Skinned& skinned, const pod::Matrix4f& inverseRoot );

	bool same( const pod::Transform<>& a, const pod::Transform<>& b ) {
		for ( int i = 0; i < 3; ++i ) if ( a.position[i] != b.position[i] || a.scale[i] != b.scale[i] ) return false;
		for ( int i = 0; i < 4; ++i ) if ( a.orientation[i] != b.orientation[i] ) return false;
		return true;
	}
	// each skin joint that has an entity (a ragdoll's are its bodies': none) with it
	template<typename F> void eachJointEntity( pod::Graph& graph, uf::Animator* animator, F&& f ) {
		const auto* instance = uf::graph::instanceOf( std::as_const( graph ) );
		if ( !animator || animator->ragdolled || !instance ) return;
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
		for ( const auto& name : graph.model->skins ) for ( auto index : storage.skins[name].joints ) {
			auto* joint = uf::animator::jointOf( animator, index );
			auto* entity = joint ? instance->entityOf( index ) : NULL;
			if ( entity && !entity->hasComponent<pod::PhysicsBody>() ) f( *joint, entity->getComponent<pod::Transform<>>() );
		}
	}
	// a joint's entity moved by something else (the editor, a script) holds its bone there: taken before the rig, which starts from it; whether one is held
	bool takeHolds( pod::Graph& graph, uf::Animator* animator ) {
		bool holding = false;
		::eachJointEntity( graph, animator, [&]( uf::Animator::Joint& joint, pod::Transform<>& transform ) {
			if ( joint.giving && !::same( transform, joint.given ) ) { joint.holding = true; joint.held = transform; }
			if ( !joint.holding ) return;
			joint.pose.position = joint.held.position; joint.pose.orientation = joint.held.orientation; joint.pose.scale = joint.held.scale;
			holding = true;
		} );
		return holding;
	}
	// skin joints' entities get the bone poses as the rig left them (what's parented to one follows; the editor shows it); a held pose is drawn even
	// where nothing else would pose the skin
	void givePoses( pod::Graph& graph, uf::Animator* animator, bool holding ) {
		::eachJointEntity( graph, animator, [&]( uf::Animator::Joint& joint, pod::Transform<>& transform ) {
			transform.position = joint.pose.position; transform.orientation = joint.pose.orientation; transform.scale = joint.pose.scale;
			joint.given = transform;
			joint.giving = true;
		} );
		if ( !holding ) return;
		animator->rig.active = true;
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
		for ( const auto& name : graph.model->skins ) storage.skins[name].settled = false;
	}
}

namespace {
	// puts the nodes where an animation has them at its time, finding the keys it is between instead of walking all of them like the queue
	void sample( uf::Animator& animator, pod::Animation& animation, float time ) {
		for ( auto& channel : animation.channels ) {
			auto* joint = uf::animator::jointOf( &animator, channel.node );
			if ( !joint || channel.sampler >= animation.samplers.size() ) continue;
			auto& sampler = animation.samplers[channel.sampler];
			const size_t count = std::min( sampler.inputs.size(), sampler.outputs.size() );
			if ( count == 0 || sampler.interpolator != "LINEAR" ) continue;
			size_t hi = count > 1 ? std::clamp<size_t>( std::upper_bound( sampler.inputs.begin(), sampler.inputs.begin() + count, time ) - sampler.inputs.begin(), 1, count - 1 ) : 0;
			const size_t lo = hi > 0 ? hi - 1 : 0;
			const float span = sampler.inputs[hi] - sampler.inputs[lo];
			const float a = span > 0.0f ? std::clamp( ( time - sampler.inputs[lo] ) / span, 0.0f, 1.0f ) : 0.0f;
			auto& transform = joint->pose;
			if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
			else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[lo], sampler.outputs[hi], a ) );
			else if ( channel.path == "scale" ) transform.scale = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
		}
	}

	// each player at its own time (a frozen skin's waits)
	void updatePlayers( pod::Graph& graph, uf::Animator& animator, float delta ) {
		if ( animator.players.empty() ) return;
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
		// by skin: one of its nodes is frozen
	#if UF_ENV_DREAMCAST
		static uf::stl::vector<uint8_t> frozen;
	#else
		static thread_local uf::stl::vector<uint8_t> frozen;
	#endif
		const auto& skins = graph.model->skins;
		frozen.assign( skins.size(), 0 );
		if ( const auto* instance = uf::graph::instanceOf( std::as_const( graph ) ) ) for ( const auto& skinned : animator.skinned ) {
			auto* entity = instance->entityOf( animator.joints[skinned.joint].node );
			if ( entity && entity->frozen() && (size_t) skinned.skin < frozen.size() ) frozen[skinned.skin] = 1;
		}
		for ( auto& player : animator.players ) {
			if ( 0 <= player.skin && (size_t) player.skin < frozen.size() && frozen[player.skin] ) continue;
			auto it = storage.animations.map.find( player.name );
			if ( it == storage.animations.map.end() ) continue;
			auto& animation = it->second;
			player.time += delta * player.speed;
			if ( animation.end > 0.0f ) player.time = player.loop ? std::fmod( player.time, animation.end ) : std::min( player.time, animation.end );
			::sample( animator, animation, player.time );
			if ( 0 <= player.skin && player.skin < (int32_t) skins.size() ) storage.skins[skins[player.skin]].settled = false;
		}
	}
}

const pod::Node* uf::graph::find( const pod::Graph& graph, int32_t index ) {
	const auto& nodes = graph.model->nodes;
	return 0 <= index && index < nodes.size() ? &nodes[index] : NULL;
}
const pod::Node* uf::graph::find( const pod::Graph& graph, const uf::stl::string& name ) {
	const auto& nodes = graph.model->nodes;
	for ( size_t i = 0; i < nodes.size(); ++i ) if ( uf::graph::nameOf( graph, (int32_t) i ) == name ) return &nodes[i];
	return NULL;
}
const pod::Node* uf::graph::nodeOf( uf::Object& entity, pod::Graph** out, uf::Object** holder ) {
	const auto* part = std::as_const( entity ).getComponentPointer<uf::graph::Part>();
	if ( !part || !part->root ) return NULL;
	// the entity its graph is a component of: its root entity (one converted), else what that is under (one loaded)
	uf::Object* at = part->root;
	if ( !at->hasComponent<pod::Graph>() || at->getComponent<pod::Graph>().rootEntity != part->root ) at = at->hasParent() ? &at->getParent().as<uf::Object>() : NULL;
	if ( !at || !at->hasComponent<pod::Graph>() ) return NULL;
	auto& graph = at->getComponent<pod::Graph>();
	const int32_t index = uf::graph::nodeIn( graph, entity );
	if ( index < 0 ) return NULL;
	if ( out ) *out = &graph;
	if ( holder ) *holder = at;
	return &graph.model->nodes[index];
}
int32_t uf::graph::nodeIn( const pod::Graph& graph, const uf::Object& entity ) {
	const auto* part = entity.getComponentPointer<uf::graph::Part>();
	return part && part->root && part->root == graph.rootEntity && part->node < (int32_t) graph.model->nodes.size() && uf::graph::entityOf( graph, part->node ) == &entity ? part->node : -1;
}
bool uf::graph::letGo( uf::Object& entity ) {
	pod::Graph* graph = NULL;
	auto* node = uf::graph::nodeOf( entity, &graph );
	auto* joint = node && graph ? uf::animator::jointOf( uf::animator::of( *graph ), (int32_t) ( node - graph->model->nodes.data() ) ) : nullptr;
	if ( !joint || !joint->holding ) return false;
	joint->holding = false;
	joint->giving = false; // (what the entity is now is not a hold: the next update gives it the bone's)
	return true;
}
bool uf::graph::holding( uf::Object& entity ) {
	pod::Graph* graph = NULL;
	auto* node = uf::graph::nodeOf( entity, &graph );
	auto* joint = node && graph ? uf::animator::jointOf( uf::animator::of( *graph ), (int32_t) ( node - graph->model->nodes.data() ) ) : nullptr;
	return joint && joint->holding;
}

void uf::graph::override( pod::Graph& graph ) {
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	auto* animator = uf::animator::of( graph );
	if ( !animator ) return;

	animator->blend.a = 0;
	animator->blend.map.clear();
	bool toNeutralPose = animator->sequence.empty();
	// each joint's pose now, by its node; nothing to play: to its rest (where its description places it)
	for ( const auto& joint : animator->joints ) {
		auto& blend = animator->blend.map[joint.node];
		blend.first = blend.second = joint.pose;
		if ( toNeutralPose ) blend.second = joint.rest;
	}
	// set our destination transform per node
	if ( !toNeutralPose ) {
		uf::stl::string name = animator->sequence.front();
		pod::Animation& animation = storage.animations.map[name];

		// load animation data
		// if ( animation.channels.empty() || animation.samplers.empty() ) ::loadAnimation( graph, name );
		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) {
			::loadAnimation( graph, name );
		}

		for ( auto& channel : animation.channels ) {
			if ( !uf::animator::jointOf( animator, channel.node ) ) continue;
			auto& override = animator->blend.map[channel.node];
			auto& sampler = animation.samplers[channel.sampler];
			if ( sampler.interpolator != "LINEAR" ) continue;
			for ( size_t i = 0; i + 1 < sampler.inputs.size() && i + 1 < sampler.outputs.size(); ++i ) { // was `size() - 1`: an empty sampler wraps the bound to SIZE_MAX and the walk runs off the buffer
				if ( !(animation.start >= sampler.inputs[i] && animation.start <= sampler.inputs[i+1]) ) continue;
				if ( channel.path == "translation" ) {
					override.second.position = sampler.outputs[i];
				} else if ( channel.path == "rotation" ) {
					override.second.orientation = uf::quaternion::normalize( sampler.outputs[i] );
				} else if ( channel.path == "scale" ) {
					override.second.scale = sampler.outputs[i];
				}
			}
		}
	}
}

void uf::graph::animate( pod::Graph& graph, const uf::stl::string& _name, float speed, bool immediate ) {
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );

	if ( !uf::graph::skinned( graph ) ) return;
	auto* animator = uf::animator::of( graph );
	if ( !animator ) return;
	uf::stl::string key = graph.model->key;
	if ( key != "" ) key += ":";
	uf::stl::string name = key + _name;

	if ( storage.animations.map.count( name ) == 0 ) {
		::loadAnimation( graph, name );
	}
	if ( storage.animations.map.count( name ) > 0 ) {
		auto& animation = storage.animations.map[name];

		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) {
			::loadAnimation( graph, name );
		}

		// if already playing, ignore it
		auto& sequence = animator->sequence;
		if ( !sequence.empty() && sequence.front() == name ) return;
		if ( immediate ) {
			while ( !sequence.empty() ) {
				// unload
				if ( graph.streams.animations ) ::unloadAnimation( graph, sequence.front() );
				sequence.pop();
			}
		}
		bool empty = sequence.empty();
		sequence.emplace(name);
		if ( empty ) uf::graph::override( graph );
		animator->speed = speed;
	}
	updateAnimation( graph, 0 );
}

void uf::graph::updateAnimation( pod::Graph& graph, float delta ) {
	// update our instances
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );

	// no skins
	if ( !uf::graph::skinned( graph ) ) {
		return;
	}
	auto* animator = uf::animator::of( graph );

	if ( !animator ) goto UPDATE;
	if ( animator->blend.a >= 0 ) goto OVERRIDE; // (a blend to the rest goes on with nothing queued)
	if ( animator->sequence.empty() ) goto UPDATE;
	{ UF_PROFILE_ZONE("graph: sample");
		auto& sequence = animator->sequence;
		uf::stl::string name = sequence.front();
		pod::Animation* animation = &storage.animations.map[name];
		// its own clock (instances share the clip)
		auto& time = animator->time;
		if ( animator->timed != name ) { animator->timed = name; time = 0.0f; }
		time += delta * animator->speed;
		if ( animation->end < time ) {
			time = animator->loop ? time - animation->end : 0;
			// go-to next animation
			if ( !animator->loop ) {
				// unload
				if ( graph.streams.animations ) ::unloadAnimation( graph, sequence.front() );
				sequence.pop();

				// out of animations, set to neutral pose
				if ( sequence.empty() ) {
					uf::graph::override( graph );
					goto OVERRIDE;
				}
				name = sequence.front();
				animation = &storage.animations.map[name];
				animator->timed = name; time = 0.0f;
			}
		}

		::sample( *animator, *animation, time );
		goto UPDATE;
	}
OVERRIDE:
	{
		// on towards what it blends to, ending on it
		const float a = std::min( 1.0f, animator->blend.a + delta * animator->blend.speed );
		for ( const auto& [ index, blend ] : animator->blend.map ) {
			auto* joint = uf::animator::jointOf( animator, index );
			if ( !joint ) continue;
			joint->pose.position = uf::vector::mix( blend.first.position, blend.second.position, a );
			joint->pose.orientation = uf::quaternion::normalize( uf::quaternion::slerp( blend.first.orientation, blend.second.orientation, a ) );
			joint->pose.scale = uf::vector::mix( blend.first.scale, blend.second.scale, a );
		}
		animator->blend.a = a;
		if ( a >= 1 ) {
			animator->blend.a = -std::numeric_limits<float>::max();
			animator->blend.map.clear();
		}
	}
UPDATE:
	if ( animator ) { UF_PROFILE_ZONE("graph: players");
		::updatePlayers( graph, *animator, delta );
	}
	{ UF_PROFILE_ZONE("graph: rig");
		const bool holding = ::takeHolds( graph, animator );
		uf::graph::solveRig( graph, delta );
		::givePoses( graph, animator, holding );
	}
	{ UF_PROFILE_ZONE("graph: joints");
		if ( animator ) {
			uf::animator::next( *animator );
			const auto inverseRoot = ::inverseRootOf( graph );
			if ( const auto* instance = uf::graph::instanceOf( std::as_const( graph ) ) ) for ( const auto& skinned : animator->skinned ) ::updateSkin( graph, *animator, *instance, skinned, inverseRoot );
		}
	}
}

namespace {
	// a skin's joints: node inverse world, joint world, joint inverse bind
	void updateSkin( pod::Graph& graph, uf::Animator& animator, const uf::graph::Instance& instance, const uf::Animator::Skinned& skinned, const pod::Matrix4f& inverseRoot ) {
		const auto& skins = graph.model->skins;
		if ( !( 0 <= skinned.skin && skinned.skin < skins.size() ) ) return;
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
		auto& skinName = skins[skinned.skin];
		auto& skin = storage.skins[skinName];
		if ( skin.posed && skin.settled ) return; // a pose does not move

		const int32_t skinnedNode = animator.joints[skinned.joint].node;
		const auto object = uf::graph::objectOf( instance.entityOf( skinnedNode ) );
		if ( !object ) return;
		const pod::Matrix4f inverseTransform = uf::matrix::inverse( uf::animator::world( &animator, skinnedNode ) );
		STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
		joints.resize( skin.joints.size() );
		const bool posed = skin.posed || animator.rig.active || animator.blend.a >= 0 || !animator.sequence.empty() || !animator.players.empty();
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto* entity = instance.entityOf( nodeID );

			bool ragdolled = entity && ( entity->hasComponent<pod::PhysicsBody>() || animator.ragdolled );
			if ( ragdolled ) {
				auto transform = uf::transform::flatten( entity->getComponent<pod::Transform<>>() );
				joints[i] = inverseTransform * ( inverseRoot * uf::transform::model( transform ) ) * skin.inverseBindMatrices[i];
			} else if ( animator.ragdolled ) {
				// one with no entity goes where the nearest above it that has one was put, as its pose has it under that one (none: as posed)
				const auto* joint = uf::animator::jointOf( &animator, nodeID );
				uf::Object* above = NULL;
				int32_t aboveNode = -1;
				for ( int32_t at = joint ? joint->parent : -1; at >= 0 && !above; at = animator.joints[at].parent ) if ( ( above = instance.entityOf( animator.joints[at].node ) ) ) aboveNode = animator.joints[at].node;
				pod::Matrix4f world = uf::animator::world( &animator, nodeID );
				if ( above ) world = inverseRoot * uf::transform::model( uf::transform::flatten( above->getComponent<pod::Transform<>>() ) ) * uf::matrix::inverse( uf::animator::world( &animator, aboveNode ) ) * world;
				joints[i] = inverseTransform * world * skin.inverseBindMatrices[i];
			} else if ( posed ) {
				joints[i] = inverseTransform * uf::animator::world( &animator, nodeID ) * skin.inverseBindMatrices[i];
			} else {
				joints[i] = uf::matrix::identity();
			}
		}
		uf::renderer::setJoints( object, joints.data(), joints.size() );
		if ( skin.posed ) skin.settled = true;
	}
}

// separate function in the event something later might need it
uf::stl::vector<pod::Bone> uf::graph::collectBones( const pod::Graph& graph, const pod::Node& node ) {
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	auto& name = graph.model->skins[node.skin];
	auto& skin = storage.skins[name];

	// (as posed: graph space)
	auto* animator = uf::animator::of( const_cast<pod::Graph&>( graph ) );
	const auto at = [&]( int32_t index ) { return uf::matrix::multiply( uf::animator::world( animator, index ), pod::Vector3f{ 0, 0, 0 } ); };
	uf::stl::vector<pod::Bone> bones( graph.model->nodes.size() );
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		const auto* joint = uf::animator::jointOf( animator, nodeID );
		if ( !joint || joint->parent < 0 || (size_t) nodeID >= bones.size() ) continue;
		bones[nodeID] = pod::Bone{ at( animator->joints[joint->parent].node ), at( nodeID ) };
	}
	return bones;
}
uf::stl::vector<pod::OBB> uf::graph::obbFromSkin( const pod::Graph& graph, const pod::Node& node ) {
	const float wThresold = 0.15f;

	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	auto& meshName = graph.model->meshes[node.mesh];
	auto& skinName = graph.model->skins[node.skin];

	auto& skin = storage.skins[skinName];
	auto& mesh = storage.meshes[meshName];

	uf::stl::vector<pod::AABB> aabbs(skin.joints.size(), {
		pod::Vector3f{ FLT_MAX, FLT_MAX, FLT_MAX },
		pod::Vector3f{-FLT_MAX,-FLT_MAX,-FLT_MAX }
	});

	// iterate through mesh to fetch attributes
	for ( const auto& view : mesh.buffer_views ) {
		auto posView	= view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];

		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );

			int bestW = -1;
			float maxWeight = 0.0f;
			for ( auto w = 0; w < 4; ++w ) {
				if ( weights[w] > maxWeight ) {
					maxWeight = weights[w];
					bestW = w;
				}
			}

			if ( bestW != -1 ) {
				float weight = weights[bestW];
				uint16_t jointID = joints[bestW];

				// transform from mesh => bone space
				pod::Vector3f localPos = uf::matrix::multiply( skin.inverseBindMatrices[jointID], pos );

				aabbs[jointID].min = uf::vector::min( aabbs[jointID].min, localPos );
				aabbs[jointID].max = uf::vector::max( aabbs[jointID].max, localPos );
			}
		}
	}

	uf::stl::vector<pod::OBB> bounds(skin.joints.size());
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto& aabb = aabbs[i];
		bounds[i] = pod::OBB{
			.center = (aabb.max + aabb.min) * 0.5f,
			.extent = uf::vector::abs(aabb.max - aabb.min) * 0.5f,
		};
	}
	return bounds;
}

namespace {
	// capsule of a limb in its joint's space: the segment and the thickness
	struct LimbShape {
		pod::Vector3f start = {}, end = {};
		float radius = 0.0f;
		bool skinned = false;
	};

	// how much of its speed a limb leaves a floor with: vphysics elasticity (surfaceproperties.txt, flesh 0.25, the two bodies' multiplied) gives a speed of its square root
	float restitutionOf( const uf::stl::string& surfaceprop ) {
		static const uf::stl::unordered_map<uf::stl::string, float> elasticity = {
			{ "player", 0.001f }, { "wood", 0.1f }, { "solidmetal", 0.1f }, { "ice", 0.1f }, { "concrete", 0.2f }, { "rubber", 0.2f }, { "tile", 0.3f }, { "carpet", 0.01f }, { "dirt", 0.01f }, { "metal", 0.25f },
		};
		auto it = elasticity.find( surfaceprop );
		return std::sqrt( it != elasticity.end() ? it->second : 0.25f ); // flesh and everything else: the default
	}

	// meshes of the hulls a ragdoll is made of, kept for the program's life
	uf::Mesh* hullMesh( const uf::stl::string& key, const pod::rig::Hull& hull, const pod::Vector3f& center ) {
		static std::deque<uf::Mesh> meshes;
		static uf::stl::unordered_map<uf::stl::string, uf::Mesh*> found;
		auto it = found.find( key );
		if ( it != found.end() ) return it->second;

		uf::stl::vector<pod::Vertex_3F2F> vertices;
		const size_t count = hull.points.size() / 3;
		for ( size_t i = 0; i < count; ++i ) {
			pod::Vector3f p = { hull.points[i * 3 + 0], hull.points[i * 3 + 1], hull.points[i * 3 + 2] };
			vertices.emplace_back( pod::Vertex_3F2F{ p - center, pod::Vector2f{} } );
		}
		uf::stl::vector<uint16_t> indices;
		for ( const auto index : hull.indices ) indices.emplace_back( (uint16_t) index );
		if ( vertices.size() < 4 || vertices.size() > 65535 || indices.size() < 12 ) return found[key] = NULL;

		auto& mesh = meshes.emplace_back();
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		return found[key] = &mesh;
	}

	// which joints get a body and which body each follows, unless its settings' ragdoll says
	struct Rig {
		uf::stl::vector<bool> hasBody; // per joint of the skin
		uf::stl::vector<int32_t> owner;
		uf::stl::vector<int32_t> parent;
		uf::stl::vector<pod::Vector3f> origin;
	};
	// a skin joint's name (its Animator joint's)
	const uf::stl::string& nameOf( uf::Animator& animator, int32_t node ) {
		static const uf::stl::string none;
		const auto* joint = uf::animator::jointOf( &animator, node );
		return joint ? joint->name : none;
	}

	Rig makeRig( uf::Animator& animator, const pod::Skin& skin, const pod::rig::Ragdoll& described ) {
		Rig rig;
		const size_t count = skin.joints.size();

		// the skin's joint by the Animator's
		uf::stl::vector<int32_t> inSkin( animator.joints.size(), -1 );
		for ( size_t i = 0; i < count; ++i ) if ( const auto* joint = uf::animator::jointOf( &animator, skin.joints[i] ) ) inSkin[joint - animator.joints.data()] = (int32_t) i;

		rig.hasBody.assign( count, true );
		if ( !described.bodies.empty() ) {
			uf::stl::unordered_set<uf::stl::string> named;
			for ( const auto& body : described.bodies ) named.insert( body.name );
			size_t found = 0;
			for ( size_t i = 0; i < count; ++i ) {
				rig.hasBody[i] = named.count( ::nameOf( animator, skin.joints[i] ) ) > 0;
				found += rig.hasBody[i] ? 1 : 0;
			}
			if ( found == 0 ) {
				UF_MSG_WARNING( "Ragdoll description names no joint of the skin, every joint gets a body" );
				rig.hasBody.assign( count, true );
			}
		}

		// the nearest joint above a node (itself included, or not) that has a body
		auto above = [&]( int32_t nodeID, bool includingSelf ) {
			const auto* self = uf::animator::jointOf( &animator, nodeID );
			if ( !self ) return (int32_t) -1;
			for ( int32_t at = includingSelf ? (int32_t) ( self - animator.joints.data() ) : self->parent; at >= 0; at = animator.joints[at].parent ) {
				int32_t j = inSkin[at];
				if ( j >= 0 && rig.hasBody[j] ) return j;
			}
			return (int32_t) -1;
		};
		rig.owner.resize( count );
		rig.parent.resize( count );
		rig.origin.resize( count );
		for ( size_t i = 0; i < count; ++i ) {
			rig.owner[i] = above( skin.joints[i], true );
			rig.parent[i] = above( skin.joints[i], false );
			rig.origin[i] = uf::matrix::multiply( uf::matrix::inverse( skin.inverseBindMatrices[i] ), pod::Vector3f{ 0, 0, 0 } );
		}
		return rig;
	}

	uf::stl::vector<LimbShape> limbShapes( const pod::Graph& graph, const pod::Node& node, const Rig& rig ) {
		auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
		auto& skin = storage.skins[graph.model->skins[node.skin]];
		auto& mesh = storage.meshes[graph.model->meshes[node.mesh]];

		// vertices of each body in its joint's space (the joint that moves the vertex most)
		uf::stl::vector<uf::stl::vector<pod::Vector3f>> vertices( skin.joints.size() );
		for ( const auto& view : mesh.buffer_views ) {
			auto posView = view["position"];
			auto jointsView = view["joints"];
			auto weightView = view["weights"];
			for ( auto i = 0; i < view.vertex.count; ++i ) {
				auto pos = uf::mesh::fetchVertex( view, posView, i );
				auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
				auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
				int best = -1; float most = 0.0f;
				for ( auto w = 0; w < 4; ++w ) if ( weights[w] > most ) { most = weights[w]; best = w; }
				if ( best == -1 || joints[best] >= skin.joints.size() ) continue;
				int32_t owner = rig.owner[joints[best]];
				if ( owner < 0 ) continue;
				vertices[owner].emplace_back( uf::matrix::multiply( skin.inverseBindMatrices[owner], pos ) );
			}
		}

		uf::stl::vector<LimbShape> shapes( skin.joints.size() );
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !rig.hasBody[i] ) continue;
			auto& shape = shapes[i];
			auto& points = vertices[i];
			shape.skinned = points.size() >= 4;

			// towards the joints of the hanging bodies, in this joint's space
			pod::Vector3f towards = {};
			size_t children = 0;
			for ( size_t c = 0; c < skin.joints.size(); ++c ) {
				if ( !rig.hasBody[c] || rig.parent[c] != (int32_t) i ) continue;
				towards += uf::matrix::multiply( skin.inverseBindMatrices[i], rig.origin[c] );
				++children;
			}
			if ( children > 0 ) towards = towards / (float) children;

			if ( !shape.skinned ) {
				// nothing follows this joint: a short stub towards its child joints, that collides with nothing
				shape.end = towards;
				shape.radius = std::max( uf::vector::norm( shape.end ) * 0.15f, 0.01f );
				continue;
			}

			// limb: a capsule along the way the joint's vertices stretch most, as long as they reach and as wide as most are
			pod::Vector3f mean = {};
			for ( auto& p : points ) mean += p;
			mean = mean / (float) points.size();
			pod::Matrix3f c = {};
			for ( auto& p : points ) {
				auto d = p - mean;
				for ( int r = 0; r < 3; ++r ) for ( int k = 0; k < 3; ++k ) c( r, k ) += d[r] * d[k];
			}
			pod::Vector3f axis = { 1, 0, 0 };
			pod::Vector3f guess = { 0.577f, 0.577f, 0.577f };
			for ( int round = 0; round < 24; ++round ) {
				pod::Vector3f next = uf::matrix::multiply( c, guess );
				float n = uf::vector::norm( next );
				if ( n < 1.0e-12f ) break;
				guess = next / n;
			}
			axis = guess;
			// which way along it: towards the child joints when there are some
			if ( uf::vector::dot( towards, axis ) < 0.0f || ( uf::vector::norm( towards ) < 1.0e-5f && uf::vector::dot( mean, axis ) < 0.0f ) ) axis = axis * -1.0f;

			float lo = FLT_MAX, hi = -FLT_MAX;
			uf::stl::vector<float> distances;
			distances.reserve( points.size() );
			for ( auto& p : points ) {
				auto d = p - mean;
				float t = uf::vector::dot( d, axis );
				lo = std::min( lo, t ); hi = std::max( hi, t );
				distances.emplace_back( uf::vector::norm( d - axis * t ) );
			}
			std::sort( distances.begin(), distances.end() );
			shape.radius = std::max( distances[(size_t) ( (float) ( distances.size() - 1 ) * 0.85f )], 0.01f );
			float mid = ( lo + hi ) * 0.5f, half = std::max( ( hi - lo ) * 0.5f - shape.radius, 0.0f );
			shape.start = mean + axis * ( mid - half );
			shape.end = mean + axis * ( mid + half );
		}
		return shapes;
	}
}

void uf::graph::rigRagdoll( pod::Graph& graph, const pod::Node& node, bool start ) {
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	auto& name = graph.model->skins[node.skin];
	auto& skin = storage.skins[name];
	auto* animator = uf::animator::of( graph );
	const auto* instance = uf::graph::instanceOf( std::as_const( graph ) );
	if ( !animator || !instance ) return;

	const auto& described = animator->rigging.ragdoll;
	auto rig = ::makeRig( *animator, skin, described );
	auto shapes = ::limbShapes( graph, node, rig );

	// what the model says about each body and joint, by the joint's name (the child's for a joint between two)
	uf::stl::unordered_map<uf::stl::string, const pod::rig::Body*> said;
	uf::stl::unordered_map<uf::stl::string, pod::Vector<float, 6>> limits;
	for ( const auto& body : described.bodies ) said[body.name] = &body;
	const bool hulls = described.hulls;
	for ( const auto& constraint : described.constraints ) {
		auto& l = limits[constraint.child];
		for ( auto k = 0; k < 6; ++k ) l[k] = constraint.limits[k];
	}

	UF_MSG_DEBUG_IN( Asset, "Ragdoll: {} joints, {} with a body ({} bodies and {} limits described)", skin.joints.size(), std::count( rig.hasBody.begin(), rig.hasBody.end(), true ), said.size(), limits.size() );

	// starting pose can be a frame of one of the graph's animations (as it is loaded: one made as it runs starts from where its joints are)
	if ( start && !described.animation.empty() ) {
		uf::stl::string key = graph.model->key;
		if ( key != "" ) key += ":";
		auto found = storage.animations.map.find( key + described.animation );
		if ( found == storage.animations.map.end() ) {
			UF_MSG_WARNING( "The ragdoll's start animation is not one of the graph's: {}", described.animation );
		} else {
			const float time = described.time;
			size_t placed = 0;
			for ( auto& channel : found->second.channels ) {
				auto& sampler = found->second.samplers[channel.sampler];
				if ( sampler.inputs.empty() || sampler.inputs.size() != sampler.outputs.size() || channel.node < 0 || channel.node >= (int32_t) graph.model->nodes.size() ) continue;
				auto* jointEntity = instance->entityOf( channel.node );
				if ( !jointEntity ) continue;
				size_t i = 0;
				while ( i + 1 < sampler.inputs.size() && sampler.inputs[i + 1] < time ) ++i;
				const size_t j = std::min( i + 1, sampler.inputs.size() - 1 );
				const float span = sampler.inputs[j] - sampler.inputs[i];
				const float a = span > 1.0e-6f ? std::clamp( ( time - sampler.inputs[i] ) / span, 0.0f, 1.0f ) : 0.0f;
				auto& transform = jointEntity->getComponent<pod::Transform<>>();
				if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[i], sampler.outputs[j], a );
				else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[i], sampler.outputs[j], a ) );
				else continue;
				++placed;
			}
			UF_MSG_DEBUG_IN( Asset, "Ragdoll starts in {} at {} s: {} of its tracks applied", found->first, time, placed );
		}
	}

	if ( start ) for ( const auto& [ jointName, angles ] : described.pose ) {
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto* jointEntity = instance->entityOf( skin.joints[i] );
			if ( ::nameOf( *animator, skin.joints[i] ) != jointName || !jointEntity ) continue;
			const float rad = (float) M_PI / 180.0f;
			const pod::Vector3f said = angles * rad;
			pod::Vector3f turn = { said.y, -said.z, -said.x };
			float angle = uf::vector::norm( turn );
			if ( angle < 1.0e-6f ) break;
			auto& transform = jointEntity->getComponent<pod::Transform<>>();
			transform.orientation = uf::quaternion::normalize( uf::quaternion::multiply( transform.orientation, uf::quaternion::axisAngle( turn / angle, angle ) ) );
			break;
		}
	}

	// one body per joint that has one: a capsule for the limb it moves
	// the first bone has one too, a Source pelvis is the root where a glTF's joints hang from an armature node
	uf::stl::vector<pod::PhysicsBody*> bodies( skin.joints.size(), NULL );
	const float density = 1000.0f; // a person is about as dense as water
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto* jointEntity = instance->entityOf( nodeID );
		if ( !rig.hasBody[i] || !jointEntity ) continue;
		auto& entity = *jointEntity;
		auto& shape = shapes[i];
		static const pod::rig::Body none;
		const auto& jointName = ::nameOf( *animator, nodeID );
		const auto known = said.find( jointName );
		const auto& says = known != said.end() ? *known->second : none;

		float length = uf::vector::distance( shape.start, shape.end );
		float radius = shape.radius;
		auto dir = length > 1.0e-5f ? ( shape.end - shape.start ) / length : pod::Vector3f{ 0, 1, 0 };
		float half = length * 0.5f;
		auto offset = ( shape.start + shape.end ) * 0.5f;

		// mass from the model, or volume at density; 0 never moves
		float mass = says.mass;
		if ( mass <= 0.0f ) mass = density * ( (float) M_PI * radius * radius * half * 2.0f + (4.0f / 3.0f) * (float) M_PI * radius * radius * radius );
		mass = std::max( mass, 0.1f );

		// the file's own shape for it, its points are about the solid's centre of mass, which is where the body is
		uf::Mesh* hull = NULL;
		pod::Vector3f hullCenter = {};
		if ( hulls && shape.skinned && !says.hull.points.empty() ) {
			hullCenter = says.hull.center;
			hull = ::hullMesh( graph.name + "|" + graph.model->key + "|" + jointName, says.hull, hullCenter );
			if ( hull ) offset = hullCenter;
		}

		auto& body = uf::physics::create( entity, mass, offset, uf::quaternion::identity() );
		bodies[i] = &body;
		// limbs don't bounce and grip; damping so a joint can sleep
		body.linearDamping = says.damping >= 0.0f ? says.damping : 0.05f;
		body.angularDamping = says.rotdamping >= 0.0f ? says.rotdamping : 0.15f;
		body.material.restitution = says.surfaceprop.empty() ? 0.0f : ::restitutionOf( says.surfaceprop );
		body.material.staticFriction = 0.8f;
		body.material.dynamicFriction = 0.6f;
		body.material.rollingFriction = 0.02f;
		body.material.spinningFriction = 0.01f;
		// a joint no vertex follows (a bone that is only there for the others) has nothing to collide with
		if ( !shape.skinned ) uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
		else {
			// limbs collide with world and other ragdolls, with each other as the group below says
			uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_RAGDOLL );
			uf::physics::setColliderMask( body, pod::Collider::MASK_RAGDOLL );
		}
		if ( hull ) uf::physics::initialize( body, *hull, true );
		else if ( half < 0.005f ) uf::physics::initialize( body, pod::Sphere{ radius } );
		else uf::physics::initialize( body, pod::Capsule{ radius, dir * half } );
	}

	// create constraints: a joint holds a limb to its parent at the joint origin, with limits
	const float swingLimit = (float) M_PI * 2.0f / 3.0f, twistLimit = (float) M_PI / 4.0f;
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		if ( !bodies[i] || rig.parent[i] < 0 || !bodies[rig.parent[i]] ) continue; // no body, or none to hang from

		auto& bodyA = *bodies[rig.parent[i]];
		auto& bodyB = *bodies[i];
		auto tA = uf::transform::flatten( *bodyA.transform );
		auto tB = uf::transform::flatten( *bodyB.transform );

		auto pivot = tB.position; // the joint
		auto along = tB.position - tA.position;
		auto axis = uf::vector::norm( along ) > 1.0e-5f ? uf::vector::normalize( along ) : pod::Vector3f{ 0, 1, 0 };

		auto& constraint = uf::physics::constrain( bodyA, bodyB );
		auto found = limits.find( ::nameOf( *animator, skin.joints[i] ) );
		if ( found == limits.end() ) {
			uf::physics::constrainConeTwist( constraint, pivot, axis, swingLimit, twistLimit );
			continue;
		}
		// limits are degrees about the bone's axes in Source's axes; (x, y, z) -> (-y, z, x) flips each turn
		auto& l = found->second;
		const float rad = (float) M_PI / 180.0f;
		pod::Vector3f lower = { l[2] * rad, -l[5] * rad, -l[1] * rad };
		pod::Vector3f upper = { l[3] * rad, -l[4] * rad, -l[0] * rad };
		auto bind = [&]( int32_t joint ) { return uf::quaternion::fromMatrix( uf::matrix::inverse( skin.inverseBindMatrices[joint] ) ); };
		auto rest = uf::quaternion::multiply( uf::quaternion::inverse( bind( rig.parent[i] ) ), bind( i ) );
		uf::physics::constrainRagdoll( constraint, pivot, lower, upper, &rest );
	}

	// limb collisions: the model's pairs only, all if it has no rules, none for joined ones; 64 bodies a group
	{
		static uint32_t groups = 0;
		uf::stl::vector<int32_t> index( skin.joints.size(), -1 );
		int32_t count = 0;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) if ( bodies[i] ) index[i] = count++;
		const bool grouped = count <= 64;
		// vphysics rule: without rules every limb collides but the ones it's joined to, with rules only the named pairs
		// a model with none (glTF) has fitted limbs overlapping at bends
		const uf::stl::string collideMode = !described.selfCollide.empty() ? described.selfCollide : !described.collide.empty() ? "pairs" : "none";
		uf::stl::vector<uint64_t> ignores( skin.joints.size(), collideMode == "all" ? 0ull : ~0ull );
		if ( collideMode == "pairs" ) for ( const auto& [ first, second ] : described.collide ) {
			int32_t a = -1, b = -1;
			for ( size_t i = 0; i < skin.joints.size(); ++i ) {
				const auto& jointName = ::nameOf( *animator, skin.joints[i] );
				if ( jointName == first ) a = (int32_t) i;
				if ( jointName == second ) b = (int32_t) i;
			}
			if ( a < 0 || b < 0 || index[a] < 0 || index[b] < 0 ) continue;
			ignores[a] &= ~( 1ull << index[b] );
			ignores[b] &= ~( 1ull << index[a] );
		}
		++groups;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !bodies[i] ) continue;
			if ( rig.parent[i] >= 0 && bodies[rig.parent[i]] ) { // the ones that are joined
				ignores[i] |= 1ull << index[rig.parent[i]];
				ignores[rig.parent[i]] |= 1ull << index[i];
			}
		}
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			if ( !bodies[i] ) continue;
			if ( grouped ) uf::physics::setColliderGroup( *bodies[i], groups, (uint32_t) index[i], ignores[i] );
			else uf::physics::setColliderMask( *bodies[i], pod::Collider::MASK_DYNAMIC & ~pod::Collider::CATEGORY_RAGDOLL );
		}
	}

	animator->ragdolled = true;
	// works only pre-init and for no scaling
}

void uf::graph::ragdoll( pod::Graph& graph, bool on ) {
	auto* animator = uf::animator::of( graph );
	const auto* instance = uf::graph::instanceOf( std::as_const( graph ) );
	if ( !animator || !instance || animator->ragdolled == on ) return;
	if ( on ) {
		for ( const auto& node : graph.model->nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) uf::graph::rigRagdoll( graph, node, false );
		return;
	}
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	for ( const auto& name : graph.model->skins ) for ( auto index : storage.skins[name].joints ) {
		auto* entity = instance->entityOf( index );
		if ( !entity || !entity->hasComponent<pod::PhysicsBody>() ) continue;
		uf::physics::destroy( *entity );
		entity->deleteComponent<pod::PhysicsBody>();
	}
	for ( auto& joint : animator->joints ) joint.giving = joint.holding = false; // (where the bodies left its entities is not a hold)
	animator->ragdolled = false;
	for ( const auto& name : graph.model->skins ) storage.skins[name].settled = false;
}
