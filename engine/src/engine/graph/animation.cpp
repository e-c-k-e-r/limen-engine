#include <uf/engine/graph/graph.h>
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

#include <deque>

namespace {
	// lazy load animations if requested
	void loadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		auto& storage = uf::graph::getStorage( graph );

		if ( storage.animations.map.count(name) == 0 ) return;
		if ( graph.streams.animations.count(name) == 0 ) return;

		auto& animation = storage.animations.map[name];
		auto& animStream = graph.streams.animations[name];


		uf::asset::Read::container_t queue;
		for ( size_t i = 0; i < animation.samplers.size(); ++i ) {
			auto& sampler = animation.samplers[i];
			auto& stream = animStream.samplers[i];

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

	void unloadAnimation( pod::Graph& graph, const uf::stl::string& name ) {
		auto& storage = uf::graph::getStorage( graph );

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

	// graph.nodes is indexed by glTF node index, the scene root is graph.root (-1), out of range reads as root
	inline bool validNode( const pod::Graph& graph, int32_t index ) {
		return 0 <= index && (size_t) index < graph.nodes.size();
	}
	pod::Matrix4f localMatrix( const pod::Graph& graph, int32_t index ) {
		auto& node = ::validNode( graph, index ) ? graph.nodes[index] : graph.root;
		auto& transform = node.transform;
		return
			uf::matrix::translate( uf::matrix::identity(), transform.position ) *
			uf::quaternion::matrix(transform.orientation) *
			uf::matrix::scale( uf::matrix::identity(), transform.scale );
	}
	pod::Matrix4f worldMatrix( const pod::Graph& graph, int32_t index ) {
		pod::Matrix4f matrix = ::localMatrix( graph, index );
		auto& node = ::validNode( graph, index ) ? graph.nodes[index] : graph.root;
		int32_t parent = node.parent;
		// the step limit only guards against a parent cycle in malformed data
		for ( size_t steps = 0; ::validNode( graph, parent ) && steps < graph.nodes.size(); ++steps ) {
			matrix = ::localMatrix( graph, parent ) * matrix;
			parent = graph.nodes[parent].parent;
		}
		return matrix;
	}
}

namespace {
	struct WorldMatrices {
		pod::Graph& graph;
		uf::stl::vector<pod::Matrix4f>& matrices;
		uf::stl::vector<uint32_t>& made; // the pass a node's matrix was made in
		uint32_t pass;
		bool hasArmature = false;
		pod::Matrix4f invArmature;

		// kept between passes on purpose, not cleared like STATIC_THREAD_LOCAL
	#if UF_ENV_DREAMCAST
		#define UF_SCRATCH static
	#else
		#define UF_SCRATCH static thread_local
	#endif
		static uf::stl::vector<pod::Matrix4f>& scratchMatrices() { UF_SCRATCH uf::stl::vector<pod::Matrix4f> v; return v; }
		static uf::stl::vector<uint32_t>& scratchMade() { UF_SCRATCH uf::stl::vector<uint32_t> v; return v; }
		static uf::stl::vector<int32_t>& scratchChain() { UF_SCRATCH uf::stl::vector<int32_t> v; return v; }
		static uint32_t& passes() { UF_SCRATCH uint32_t v = 0; return v; }
	#undef UF_SCRATCH

		WorldMatrices( pod::Graph& g ) : graph( g ), matrices( scratchMatrices() ), made( scratchMade() ) {
			if ( matrices.size() < graph.nodes.size() ) { matrices.resize( graph.nodes.size() ); made.resize( graph.nodes.size(), 0 ); }
			if ( ++passes() == 0 ) { std::fill( made.begin(), made.end(), 0 ); passes() = 1; }
			pass = passes();
		}
		// the world matrix of a node (what `::worldMatrix` is): its parents' each made once
		const pod::Matrix4f& of( int32_t index ) {
			if ( !::validNode( graph, index ) ) { root = ::localMatrix( graph, index ); return root; }
			if ( made[index] == pass ) return matrices[index];
			auto& chain = scratchChain();
			chain.clear();
			int32_t at = index;
			while ( ::validNode( graph, at ) && made[at] != pass && chain.size() <= graph.nodes.size() ) { chain.emplace_back( at ); at = graph.nodes[at].parent; }
			while ( !chain.empty() ) {
				const int32_t node = chain.back();
				chain.pop_back();
				const int32_t parent = graph.nodes[node].parent;
				matrices[node] = ::validNode( graph, parent ) && made[parent] == pass ? matrices[parent] * ::localMatrix( graph, node ) : ::localMatrix( graph, node );
				made[node] = pass;
			}
			return matrices[index];
		}
		const pod::Matrix4f& armature() {
			if ( !hasArmature ) {
				hasArmature = true;
				invArmature = uf::matrix::identity();
				if ( graph.root.entity && graph.root.entity->hasComponent<pod::Transform<>>() ) {
					auto armTf = uf::transform::flatten( graph.root.entity->getComponent<pod::Transform<>>() );
					invArmature = uf::matrix::inverse( uf::transform::model( armTf ) );
				}
			}
			return invArmature;
		}
		pod::Matrix4f root;
	};

	void updateSkin( pod::Graph& graph, pod::Node& node, WorldMatrices& worlds );

	bool same( const pod::Transform<>& a, const pod::Transform<>& b ) {
		for ( int i = 0; i < 3; ++i ) if ( a.position[i] != b.position[i] || a.scale[i] != b.scale[i] ) return false;
		for ( int i = 0; i < 4; ++i ) if ( a.orientation[i] != b.orientation[i] ) return false;
		return true;
	}
	// a skin's joints' entities are given where the bones are (what is parented to one goes with it, the editor shows it), and a joint's entity that someone else moved since holds its bone there; a ragdoll's are its bodies'
	void bridge( pod::Graph& graph ) {
		if ( uf::graph::flags( graph ).ragdolled ) return;
		auto& storage = uf::graph::getStorage( graph );
		bool holding = false;
		for ( auto& name : graph.skins ) for ( auto index : storage.skins[name].joints ) {
			if ( !::validNode( graph, index ) ) continue;
			auto& node = graph.nodes[index];
			if ( !node.entity || node.entity->hasComponent<pod::PhysicsBody>() ) continue;
			auto& transform = node.entity->getComponent<pod::Transform<>>();
			if ( node.giving && !::same( transform, node.given ) ) { node.holding = true; node.held = transform; }
			if ( node.holding ) { node.transform.position = node.held.position; node.transform.orientation = node.held.orientation; node.transform.scale = node.held.scale; holding = true; }
			transform.position = node.transform.position; transform.orientation = node.transform.orientation; transform.scale = node.transform.scale;
			node.given = transform;
			node.giving = true;
		}
		// a held pose is drawn even where nothing else would pose the skin
		if ( holding ) {
			graph.rig.active = true;
			for ( auto& name : graph.skins ) storage.skins[name].settled = false;
		}
	}
}

namespace {
	// puts the nodes where an animation has them at its time, finding the keys it is between instead of walking all of them like the queue
	void sample( pod::Graph& graph, pod::Animation& animation, float time ) {
		for ( auto& channel : animation.channels ) {
			if ( !::validNode( graph, channel.node ) || channel.sampler >= animation.samplers.size() ) continue;
			auto& sampler = animation.samplers[channel.sampler];
			const size_t count = std::min( sampler.inputs.size(), sampler.outputs.size() );
			if ( count == 0 || sampler.interpolator != "LINEAR" ) continue;
			size_t hi = count > 1 ? std::clamp<size_t>( std::upper_bound( sampler.inputs.begin(), sampler.inputs.begin() + count, time ) - sampler.inputs.begin(), 1, count - 1 ) : 0;
			const size_t lo = hi > 0 ? hi - 1 : 0;
			const float span = sampler.inputs[hi] - sampler.inputs[lo];
			const float a = span > 0.0f ? std::clamp( ( time - sampler.inputs[lo] ) / span, 0.0f, 1.0f ) : 0.0f;
			auto& transform = graph.nodes[channel.node].transform;
			if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
			else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[lo], sampler.outputs[hi], a ) );
			else if ( channel.path == "scale" ) transform.scale = uf::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
		}
	}

	void updatePlayers( pod::Graph& graph, float delta ) {
		if ( graph.players.empty() ) return;
		auto& storage = uf::graph::getStorage( graph );
		uf::stl::vector<const pod::Node*> nodeOfSkin;
		for ( auto& node : graph.nodes ) {
			if ( node.skin < 0 || !node.entity || !node.entity->frozen() ) continue;
			if ( nodeOfSkin.size() <= (size_t) node.skin ) nodeOfSkin.resize( node.skin + 1, NULL );
			nodeOfSkin[node.skin] = &node;
		}
		for ( auto& player : graph.players ) {
			if ( 0 <= player.skin && (size_t) player.skin < nodeOfSkin.size() && nodeOfSkin[player.skin] ) continue;
			auto it = storage.animations.map.find( player.name );
			if ( it == storage.animations.map.end() ) continue;
			auto& animation = it->second;
			animation.cur += delta * player.speed;
			if ( animation.end > 0.0f ) animation.cur = player.loop ? std::fmod( animation.cur, animation.end ) : std::min( animation.cur, animation.end );
			::sample( graph, animation, animation.cur );
			if ( 0 <= player.skin && player.skin < (int32_t) graph.skins.size() ) storage.skins[graph.skins[player.skin]].settled = false;
		}
	}
}

pod::Node* uf::graph::find( pod::Graph& graph, int32_t index ) {
	return 0 <= index && index < graph.nodes.size() ? &graph.nodes[index] : NULL;
}
pod::Node* uf::graph::find( pod::Graph& graph, const uf::stl::string& name ) {
	for ( auto& node : graph.nodes ) if ( node.name == name ) return &node;
	return NULL;
}
pod::Node* uf::graph::nodeOf( uf::Object& entity, pod::Graph** out ) {
	for ( uf::Entity* at = entity.hasParent() ? &entity.getParent() : NULL; at; at = at->hasParent() ? &at->getParent() : NULL ) {
		if ( !at->hasComponent<pod::Graph>() ) continue;
		auto& graph = at->getComponent<pod::Graph>();
		const int32_t index = uf::graph::nodeIn( graph, entity );
		if ( index < 0 ) continue;
		if ( out ) *out = &graph;
		return &graph.nodes[index];
	}
	return NULL;
}
int32_t uf::graph::nodeIn( const pod::Graph& graph, const uf::Object& entity ) {
	const auto scan = [&]( const uf::description::Description* d ) -> int32_t {
		for ( size_t i = 0; i < graph.nodes.size(); ++i ) if ( graph.nodes[i].entity == &entity && ( !d || graph.nodes[i].description.get() == d ) ) return (int32_t) i;
		return -1;
	};
	if ( graph.nodeIds.empty() ) return scan( nullptr ); // (not described: a graph made in code)
	const auto* origin = uf::description::originOf( entity );
	const auto* d = origin ? origin->description : nullptr;
	if ( !d ) return -1; // (a node's entity is made from its node's description)
	if ( !d->id.valid() ) return scan( d ); // (an ID another node said first: none)
	const auto found = graph.nodeIds.find( d->id.key() );
	if ( found == graph.nodeIds.end() ) return -1;
	if ( found->second < (int32_t) graph.nodes.size() && graph.nodes[found->second].description.get() == d ) return graph.nodes[found->second].entity == &entity ? found->second : -1;
	return scan( d ); // (moved since it was described, or another's ID)
}
bool uf::graph::letGo( uf::Object& entity ) {
	auto* node = uf::graph::nodeOf( entity );
	if ( !node || !node->holding ) return false;
	node->holding = false;
	node->giving = false; // (what the entity is now is not a hold: the next update gives it the bone's)
	return true;
}

void uf::graph::override( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );

	graph.settings.animations.override.a = 0;
	graph.settings.animations.override.map.clear();
	bool toNeutralPose = graph.sequence.empty();
	// store every node's current transform
	for ( auto& node : graph.nodes ) {
		graph.settings.animations.override.map[node.index].first = node.transform;
		graph.settings.animations.override.map[node.index].second = node.transform;
		if ( toNeutralPose ) {
			graph.settings.animations.override.map[node.index].second.position = { 0, 0, 0 };
			graph.settings.animations.override.map[node.index].second.orientation = { 0, 0, 0, 1 };
			graph.settings.animations.override.map[node.index].second.scale = { 1, 1, 1 };
		}
	}
	// set our destination transform per node
	if ( !toNeutralPose ) {
		uf::stl::string name = graph.sequence.front();
		pod::Animation& animation = storage.animations.map[name];

		// load animation data
		// if ( animation.channels.empty() || animation.samplers.empty() ) ::loadAnimation( graph, name );
		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) {
			::loadAnimation( graph, name );
		}

		for ( auto& channel : animation.channels ) {
			auto& override = graph.settings.animations.override.map[channel.node];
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
	auto& storage = uf::graph::getStorage( graph );

	if ( !uf::graph::skinned( graph ) ) return;
	uf::stl::string key = graph.settings.key;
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
		if ( !graph.sequence.empty() && graph.sequence.front() == name ) return;
		if ( immediate ) {
			while ( !graph.sequence.empty() ) {
				// unload
				if ( graph.settings.stream.animations ) ::unloadAnimation( graph, graph.sequence.front() );
				graph.sequence.pop();
			}
		}
		bool empty = graph.sequence.empty();
		graph.sequence.emplace(name);
		if ( empty ) uf::graph::override( graph );
		graph.settings.animations.speed = speed;
	}
	updateAnimation( graph, 0 );
}

void uf::graph::updateAnimation( pod::Graph& graph, float delta ) {
	// update our instances
	auto& storage = uf::graph::getStorage( graph );

	// no skins
	if ( !uf::graph::skinned( graph ) ) {
		return;
	}

	if ( graph.sequence.empty() ) goto UPDATE;
	if ( graph.settings.animations.override.a >= 0 ) goto OVERRIDE;
	{ UF_PROFILE_ZONE("graph: sample");
		uf::stl::string name = graph.sequence.front();
		pod::Animation* animation = &storage.animations.map[name]; // &graph.animations[name];
		// own time, `cur` is the animation's and would be shared by graphs playing it by name
		auto& time = graph.settings.animations.time;
		if ( graph.settings.animations.timed != name ) { graph.settings.animations.timed = name; time = 0.0f; }
		time += delta * graph.settings.animations.speed; // * graph.settings.animations.override.speed;
		if ( animation->end < time ) {
			time = graph.settings.animations.loop ? time - animation->end : 0;
			// go-to next animation
			if ( !graph.settings.animations.loop ) {
				// unload
				if ( graph.settings.stream.animations ) ::unloadAnimation( graph, graph.sequence.front() );
				graph.sequence.pop();

				// out of animations, set to neutral pose
				if ( graph.sequence.empty() ) {
					uf::graph::override( graph );
					goto OVERRIDE;
				}
				name = graph.sequence.front();
				animation = &storage.animations.map[name]; // &graph.animations[name];
				graph.settings.animations.timed = name; time = 0.0f;
			}
		}
		animation->cur = time;

		// load animation data
		// if ( animation->channels.empty() || animation->samplers.empty() ) ::loadAnimation( graph, name );

		::sample( graph, *animation, time );
		goto UPDATE;
	}
OVERRIDE:
	for ( auto pair : graph.settings.animations.override.map ) {
		graph.nodes[pair.first].transform.position = uf::vector::mix( pair.second.first.position, pair.second.second.position, graph.settings.animations.override.a );
		graph.nodes[pair.first].transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp(pair.second.first.orientation, pair.second.second.orientation, graph.settings.animations.override.a) );
		graph.nodes[pair.first].transform.scale = uf::vector::mix( pair.second.first.scale, pair.second.second.scale, graph.settings.animations.override.a );
	}
	// finished our overrided interpolation, clear it
	if ( (graph.settings.animations.override.a += delta * graph.settings.animations.override.speed) >= 1 ) {
		graph.settings.animations.override.a = -std::numeric_limits<float>::max();
		graph.settings.animations.override.map.clear();
	}
UPDATE:
	{ UF_PROFILE_ZONE("graph: players");
		::updatePlayers( graph, delta );
	}
	{ UF_PROFILE_ZONE("graph: rig");
		uf::graph::solveRig( graph, delta );
	}
	{ UF_PROFILE_ZONE("graph: joint entities");
		::bridge( graph );
	}
	{ UF_PROFILE_ZONE("graph: joints");
		WorldMatrices worlds( graph );
		for ( auto& node : graph.nodes ) ::updateSkin( graph, node, worlds );
	}
}
void uf::graph::updateAnimation( pod::Graph& graph, pod::Node& node ) {
	WorldMatrices worlds( graph );
	::updateSkin( graph, node, worlds );
}

namespace {
	// a skin's joints: node inverse world, joint world, joint inverse bind
	void updateSkin( pod::Graph& graph, pod::Node& node, WorldMatrices& worlds ) {
		if ( !( 0 <= node.skin && node.skin < graph.skins.size() ) ) return;
		auto& storage = uf::graph::getStorage( graph );
		auto& skinName = graph.skins[node.skin];
		auto& skin = storage.skins[skinName];
		if ( skin.posed && skin.settled ) return; // a pose does not move

		const pod::Matrix4f inverseTransform = uf::matrix::inverse( worlds.of( node.index ) );
		if ( !uf::graph::hasObject( node ) ) return;
		STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
		joints.resize( skin.joints.size() );
		const bool posed = skin.posed || graph.rig.active || graph.settings.animations.override.a >= 0 || !graph.sequence.empty();
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& joint = graph.nodes[nodeID];

			bool ragdolled = joint.entity && ( joint.entity->hasComponent<pod::PhysicsBody>() || graph.flags.ragdolled );
			if ( ragdolled ) {
				auto transform = uf::transform::flatten( joint.entity->getComponent<pod::Transform<>>() );
				joints[i] = inverseTransform * ( worlds.armature() * uf::transform::model( transform ) ) * skin.inverseBindMatrices[i];
			} else if ( posed ) {
				joints[i] = inverseTransform * worlds.of( nodeID ) * skin.inverseBindMatrices[i];
			} else {
				joints[i] = uf::matrix::identity();
			}
		}
		uf::renderer::setJoints( node.object, joints.data(), joints.size() );
		if ( skin.posed ) skin.settled = true;
	}
}

// separate function in the event something later might need it
uf::stl::vector<pod::Bone> uf::graph::collectBones( const pod::Graph& graph, const pod::Node& node ) {
	auto& storage = uf::graph::getStorage( graph );
	auto& name = graph.skins[node.skin];
	auto& skin = storage.skins[name];

	uf::stl::vector<pod::Bone> bones( graph.nodes.size() );
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto& node = graph.nodes[nodeID];
		if ( node.parent < 0 ) continue;
		auto& parent = graph.nodes[node.parent];

		auto tA = uf::transform::flatten( parent.transform );
		auto tB = uf::transform::flatten( node.transform );

		bones[nodeID] = pod::Bone{ tA.position, tB.position };
	}
	return bones;
}
uf::stl::vector<pod::OBB> uf::graph::obbFromSkin( const pod::Graph& graph, const pod::Node& node ) {
	const float wThresold = 0.15f;

	auto& storage = uf::graph::getStorage( graph );
	auto& meshName = graph.meshes[node.mesh];
	auto& skinName = graph.skins[node.skin];
	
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
	Rig makeRig( const pod::Graph& graph, const pod::Skin& skin, const pod::rig::Ragdoll& described ) {
		Rig rig;
		const size_t count = skin.joints.size();

		uf::stl::vector<int32_t> jointOf( graph.nodes.size(), -1 );
		for ( size_t i = 0; i < count; ++i ) if ( 0 <= skin.joints[i] && skin.joints[i] < (int32_t) graph.nodes.size() ) jointOf[skin.joints[i]] = (int32_t) i;

		rig.hasBody.assign( count, true );
		if ( !described.bodies.empty() ) {
			uf::stl::unordered_set<uf::stl::string> named;
			for ( const auto& body : described.bodies ) named.insert( body.name );
			size_t found = 0;
			for ( size_t i = 0; i < count; ++i ) {
				rig.hasBody[i] = named.count( graph.nodes[skin.joints[i]].name ) > 0;
				found += rig.hasBody[i] ? 1 : 0;
			}
			if ( found == 0 ) {
				UF_MSG_WARNING( "Ragdoll description names no joint of the skin, every joint gets a body" );
				rig.hasBody.assign( count, true );
			}
		}

		// the nearest joint above a node (itself included, or not) that has a body
		auto above = [&]( int32_t nodeID, bool includingSelf ) {
			for ( int32_t n = nodeID; 0 <= n && n < (int32_t) graph.nodes.size(); n = graph.nodes[n].parent ) {
				if ( n == nodeID && !includingSelf ) continue;
				int32_t j = jointOf[n];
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
		auto& storage = uf::graph::getStorage( graph );
		auto& skin = storage.skins[graph.skins[node.skin]];
		auto& mesh = storage.meshes[graph.meshes[node.mesh]];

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

void uf::graph::rigRagdoll( pod::Graph& graph, pod::Node& node ) {
	auto& storage = uf::graph::getStorage( graph );
	auto& name = graph.skins[node.skin];
	auto& skin = storage.skins[name];

	const auto& described = graph.settings.ragdoll;
	auto rig = ::makeRig( graph, skin, described );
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

	// starting pose can be a frame of one of the graph's animations
	if ( !described.animation.empty() ) {
		uf::stl::string key = graph.settings.key;
		if ( key != "" ) key += ":";
		auto found = storage.animations.map.find( key + described.animation );
		if ( found == storage.animations.map.end() ) {
			UF_MSG_WARNING( "The ragdoll's start animation is not one of the graph's: {}", described.animation );
		} else {
			const float time = described.time;
			size_t placed = 0;
			for ( auto& channel : found->second.channels ) {
				auto& sampler = found->second.samplers[channel.sampler];
				if ( sampler.inputs.empty() || sampler.inputs.size() != sampler.outputs.size() || channel.node < 0 || channel.node >= (int32_t) graph.nodes.size() ) continue;
				auto& jointNode = graph.nodes[channel.node];
				if ( !jointNode.entity ) continue;
				size_t i = 0;
				while ( i + 1 < sampler.inputs.size() && sampler.inputs[i + 1] < time ) ++i;
				const size_t j = std::min( i + 1, sampler.inputs.size() - 1 );
				const float span = sampler.inputs[j] - sampler.inputs[i];
				const float a = span > 1.0e-6f ? std::clamp( ( time - sampler.inputs[i] ) / span, 0.0f, 1.0f ) : 0.0f;
				auto& transform = jointNode.entity->getComponent<pod::Transform<>>();
				if ( channel.path == "translation" ) transform.position = uf::vector::mix( sampler.outputs[i], sampler.outputs[j], a );
				else if ( channel.path == "rotation" ) transform.orientation = uf::quaternion::normalize( uf::quaternion::slerp( sampler.outputs[i], sampler.outputs[j], a ) );
				else continue;
				++placed;
			}
			UF_MSG_DEBUG_IN( Asset, "Ragdoll starts in {} at {} s: {} of its tracks applied", found->first, time, placed );
		}
	}

	for ( const auto& [ jointName, angles ] : described.pose ) {
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto& jointNode = graph.nodes[skin.joints[i]];
			if ( jointNode.name != jointName || !jointNode.entity ) continue;
			const float rad = (float) M_PI / 180.0f;
			const pod::Vector3f said = angles * rad;
			pod::Vector3f turn = { said.y, -said.z, -said.x };
			float angle = uf::vector::norm( turn );
			if ( angle < 1.0e-6f ) break;
			auto& transform = jointNode.entity->getComponent<pod::Transform<>>();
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
		auto& jointNode = graph.nodes[nodeID];
		if ( !rig.hasBody[i] || !jointNode.entity ) continue;
		auto& entity = *jointNode.entity;
		auto& shape = shapes[i];
		static const pod::rig::Body none;
		const auto known = said.find( jointNode.name );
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
			hull = ::hullMesh( graph.name + "|" + graph.settings.key + "|" + jointNode.name, says.hull, hullCenter );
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
		auto found = limits.find( graph.nodes[skin.joints[i]].name );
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
				auto& jointName = graph.nodes[skin.joints[i]].name;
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

	graph.flags.ragdolled = true;
	// works only pre-init and for no scaling
}
