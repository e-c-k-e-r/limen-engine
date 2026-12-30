#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/constraints.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/memory/map.h>
#include <limen/ext/xatlas/xatlas.h>

#include <limen/engine/ext.h>

#include <algorithm>
#include <mutex>

namespace {
	// lazy load animations if requested
	void loadAnimation( limen::Object& root, const limen::stl::string& name ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

		if ( resources.animations.map.count(name) == 0 ) return;
		const auto& streams = limen::graph::modelOf( root ).streams.animations;
		const auto found = streams.find( name );
		if ( found == streams.end() ) return;

		auto& animation = resources.animations.map[name];
		const auto& animStream = found->second;


		limen::asset::Read::container_t queue;
		for ( size_t i = 0; i < animation.samplers.size(); ++i ) {
			auto& sampler = animation.samplers[i];
			const auto& stream = animStream.samplers[i];

			if ( !sampler.inputs.empty() ) continue;

			if ( stream.inputs.length > 0 ) {
				sampler.inputs.resize( stream.inputs.length / sizeof(float) );
				limen::asset::read( queue, stream.inputs.filename, stream.inputs.offset, stream.inputs.length, (uint8_t*)(sampler.inputs.data()) );
			}

			if ( stream.outputs.length > 0 ) {
				sampler.outputs.resize( stream.outputs.length / sizeof(pod::Vector4f) );
				limen::asset::read( queue, stream.outputs.filename, stream.outputs.offset, stream.outputs.length, (uint8_t*)(sampler.outputs.data()) );
			}
		}

		limen::asset::processIO( queue );
	}
	// a streamed clip's data read when it is not in: never read, or let go of by another root while this one was away
	void readClip( limen::Object& root, const limen::stl::string& name, const pod::Animation& animation ) {
		if ( !animation.samplers.empty() && animation.samplers[0].inputs.empty() ) ::loadAnimation( root, name );
	}

	// whether another Animator of the root's holder plays or queues a clip; clip data is the holder's
	bool heldElsewhere( limen::Object& root, const limen::stl::string& name ) {
		for ( auto* other : limen::graph::ofHolder<limen::Animators>( root ).roots ) {
			const auto* animator = other && other != &root ? limen::animator::of( *other ) : nullptr;
			if ( !animator ) continue;
			for ( const auto& player : animator->players ) if ( player.name == name ) return true;
			for ( auto queued = animator->sequence; !queued.empty(); queued.pop() ) if ( queued.front() == name ) return true; // a copy: a queue cannot be iterated
		}
		return false;
	}

	// skipped while another Animator holds it
	void unloadAnimation( limen::Object& root, const limen::stl::string& name ) {
		if ( ::heldElsewhere( root, name ) ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

		if ( resources.animations.map.count(name) == 0 ) return;
		auto& animation = resources.animations.map[name];

		for ( auto& sampler : animation.samplers ) {
			sampler.inputs.clear();
			sampler.outputs.clear();
		#if LIMEN_ENV_DREAMCAST
			sampler.inputs.shrink_to_fit();
			sampler.outputs.shrink_to_fit();
		#endif
		}
	}

	// inverse of the root's world matrix; ragdoll joints come from bodies in world space
	pod::Matrix4f inverseRootOf( const limen::Object& root ) {
		if ( !root.hasComponent<pod::Transform<>>() ) return limen::matrix::identity();
		return limen::matrix::inverse( limen::transform::model( limen::transform::flatten( root.getComponent<pod::Transform<>>() ) ) );
	}

	void updateSkin( limen::Object& root, limen::Animator& animator, const limen::graph::Instance& instance, limen::Animator::Skinned& skinned, const pod::Matrix4f& inverseRoot );

	bool same( const pod::Transform<>& a, const pod::Transform<>& b ) {
		for ( int i = 0; i < 3; ++i ) if ( a.position[i] != b.position[i] || a.scale[i] != b.scale[i] ) return false;
		for ( int i = 0; i < 4; ++i ) if ( a.orientation[i] != b.orientation[i] ) return false;
		return true;
	}
	// a body on a bone that the bone moves, of no mass (limen::animator::rigFollowers), rather than one moving it
	bool follows( const limen::Entity& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return false;
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.inverseMass == 0.0f && !body.activity.frozen;
	}
	// each skin joint with an entity; none while ragdolled, the bodies own them; `followed`: with a body that follows it too
	template<typename F> void eachJointEntity( limen::Object& root, limen::Animator* animator, bool followed, F&& f ) {
		const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
		if ( !animator || animator->ragdolled || !instance ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		for ( const auto& name : limen::graph::modelOf( root ).skins ) for ( auto index : resources.skins[name].joints ) {
			auto* joint = limen::animator::jointOf( animator, index );
			auto* entity = joint ? instance->entityOf( index ) : NULL;
			if ( entity && ( !entity->hasComponent<pod::PhysicsBody>() || ( followed && ::follows( *entity ) ) ) ) f( *joint, entity->getComponent<pod::Transform<>>() );
		}
	}
	// a joint entity moved by the editor or a script holds its bone there; read before the rig, which starts from it; whether any is held
	bool takeHolds( limen::Object& root, limen::Animator* animator ) {
		bool holding = false;
		::eachJointEntity( root, animator, false, [&]( limen::Animator::Joint& joint, pod::Transform<>& transform ) {
			if ( joint.giving && !::same( transform, joint.given ) ) { joint.holding = true; joint.held = transform; }
			if ( !joint.holding ) return;
			joint.pose.position = joint.held.position; joint.pose.orientation = joint.held.orientation; joint.pose.scale = joint.held.scale;
			holding = true;
		} );
		return holding;
	}
	// skin joint entities get the bone poses the rig left, so children and bodies that follow follow; a held pose redraws the skin even when nothing
	// else moved. A follower's entity the physics writes back between (never a hold) is given only a pose that moved: its body moves only then
	void givePoses( limen::Object& root, limen::Animator* animator, bool holding ) {
		::eachJointEntity( root, animator, true, [&]( limen::Animator::Joint& joint, pod::Transform<>& transform ) {
			pod::Transform<> given = transform;
			given.position = joint.pose.position; given.orientation = joint.pose.orientation; given.scale = joint.pose.scale;
			if ( joint.giving && ::same( given, joint.given ) ) return;
			transform = given;
			joint.given = transform;
			joint.giving = true;
		} );
		if ( !holding ) return;
		animator->rig.active = true;
		for ( auto& skinned : animator->skinned ) skinned.sent = 0;
	}
}

namespace {
	// poses the nodes at a time, binary searching the keys instead of walking them like the queue does
	void sample( limen::Animator& animator, pod::Animation& animation, float time ) {
		for ( auto& channel : animation.channels ) {
			auto* joint = limen::animator::jointOf( &animator, channel.node );
			if ( !joint || channel.sampler >= animation.samplers.size() ) continue;
			auto& sampler = animation.samplers[channel.sampler];
			const size_t count = std::min( sampler.inputs.size(), sampler.outputs.size() );
			if ( count == 0 || sampler.interpolator != "LINEAR" ) continue;
			size_t hi = count > 1 ? std::clamp<size_t>( std::upper_bound( sampler.inputs.begin(), sampler.inputs.begin() + count, time ) - sampler.inputs.begin(), 1, count - 1 ) : 0;
			const size_t lo = hi > 0 ? hi - 1 : 0;
			const float span = sampler.inputs[hi] - sampler.inputs[lo];
			const float a = span > 0.0f ? std::clamp( ( time - sampler.inputs[lo] ) / span, 0.0f, 1.0f ) : 0.0f;
			auto& transform = joint->pose;
			if ( channel.path == "translation" ) transform.position = limen::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
			else if ( channel.path == "rotation" ) transform.orientation = limen::quaternion::normalize( limen::quaternion::slerp( sampler.outputs[lo], sampler.outputs[hi], a ) );
			else if ( channel.path == "scale" ) transform.scale = limen::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a );
		}
	}

	// a clip's channels at a time, how much of each joint it gives `weight`, added into `out` (a grid's cells weighed together)
	struct Pose {
		limen::stl::vector<pod::Transform<>> at; // sums, then the weighed pose
		limen::stl::vector<pod::Vector3f> weights; // given to each joint's position, orientation, scale; 0 none
		void reset( size_t joints ) {
			at.assign( joints, pod::Transform<>{} );
			for ( auto& t : at ) { t.orientation = { 0, 0, 0, 0 }; t.scale = {}; }
			weights.assign( joints, pod::Vector3f{} );
		}
	};
	constexpr int DEEPEST = 4; // layers of layers
	Pose& scratch( int depth ) {
	#if LIMEN_ENV_DREAMCAST
		static Pose poses[DEEPEST + 1];
	#else
		static thread_local Pose poses[DEEPEST + 1];
	#endif
		return poses[std::clamp( depth, 0, DEEPEST )];
	}
	void sampleInto( limen::Animator& animator, pod::Animation& animation, float time, float weight, Pose& out ) {
		for ( auto& channel : animation.channels ) {
			auto* joint = limen::animator::jointOf( &animator, channel.node );
			if ( !joint || channel.sampler >= animation.samplers.size() ) continue;
			auto& sampler = animation.samplers[channel.sampler];
			const size_t count = std::min( sampler.inputs.size(), sampler.outputs.size() );
			if ( count == 0 || sampler.interpolator != "LINEAR" ) continue;
			size_t hi = count > 1 ? std::clamp<size_t>( std::upper_bound( sampler.inputs.begin(), sampler.inputs.begin() + count, time ) - sampler.inputs.begin(), 1, count - 1 ) : 0;
			const size_t lo = hi > 0 ? hi - 1 : 0;
			const float span = sampler.inputs[hi] - sampler.inputs[lo];
			const float a = span > 0.0f ? std::clamp( ( time - sampler.inputs[lo] ) / span, 0.0f, 1.0f ) : 0.0f;
			const size_t i = (size_t) ( joint - animator.joints.data() );
			auto& sum = out.at[i];
			if ( channel.path == "translation" ) { sum.position += pod::Vector3f( limen::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a ) ) * weight; out.weights[i].x += weight; }
			else if ( channel.path == "rotation" ) {
				auto q = limen::quaternion::normalize( limen::quaternion::slerp( sampler.outputs[lo], sampler.outputs[hi], a ) );
				if ( sum.orientation.x * q.x + sum.orientation.y * q.y + sum.orientation.z * q.z + sum.orientation.w * q.w < 0.0f ) q = { -q.x, -q.y, -q.z, -q.w }; // (the same way round as the rest)
				sum.orientation = { sum.orientation.x + q.x * weight, sum.orientation.y + q.y * weight, sum.orientation.z + q.z * weight, sum.orientation.w + q.w * weight };
				out.weights[i].y += weight;
			}
			else if ( channel.path == "scale" ) { sum.scale += pod::Vector3f( limen::vector::mix( sampler.outputs[lo], sampler.outputs[hi], a ) ) * weight; out.weights[i].z += weight; }
		}
	}
	// a clip's pose at a share of its length: its channels, or its grid's cells weighed by its animator's parameters (the four about them)
	void poseOf( limen::Object& root, limen::Animator& animator, const limen::stl::string& prefix, pod::Animation& clip, float share, Pose& out ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		out.reset( animator.joints.size() );
		const auto at = [&]( pod::Animation& a ) { return a.start + share * std::max( 0.0f, a.end - a.start ); };
		const auto& grid = clip.grid;
		if ( grid.cells.empty() ) ::sampleInto( animator, clip, at( clip ), 1.0f, out );
		else {
			// along each parameter: the cells either side of its value, and how far between
			uint32_t low[2] = { 0, 0 }, high[2] = { 0, 0 };
			float between[2] = { 0, 0 };
			const uint32_t counts[2] = { std::max<uint32_t>( 1, grid.columns ), std::max<uint32_t>( 1, grid.rows ) };
			for ( int k = 0; k < 2; ++k ) {
				if ( counts[k] < 2 || (size_t) k >= grid.parameters.size() ) continue;
				const float from = grid.from[k], to = grid.to[k];
				const auto found = animator.parameters.find( grid.parameters[k] );
				const float value = found != animator.parameters.end() ? found->second : 0.0f;
				const float s = to != from ? std::clamp( ( value - from ) / ( to - from ), 0.0f, 1.0f ) * float( counts[k] - 1 ) : 0.0f;
				low[k] = std::min( (uint32_t) s, counts[k] - 1 ); high[k] = std::min( low[k] + 1, counts[k] - 1 ); between[k] = s - (float) low[k];
			}
			const uint32_t columns[2] = { low[0], high[0] }, rows[2] = { low[1], high[1] };
			for ( int r = 0; r < 2; ++r ) for ( int c = 0; c < 2; ++c ) {
				const float weight = ( c ? between[0] : 1.0f - between[0] ) * ( r ? between[1] : 1.0f - between[1] );
				const size_t cell = (size_t) columns[c] + (size_t) rows[r] * counts[0];
				if ( weight <= 1.0e-4f || cell >= grid.cells.size() ) continue;
				const auto name = prefix + grid.cells[cell];
				auto found = resources.animations.map.find( name );
				if ( found == resources.animations.map.end() ) continue;
				::readClip( root, name, found->second );
				::sampleInto( animator, found->second, at( found->second ), weight, out );
			}
		}
		for ( size_t i = 0; i < out.at.size(); ++i ) {
			const auto& w = out.weights[i];
			if ( w.x > 0.0f ) out.at[i].position = out.at[i].position / w.x;
			if ( w.y > 0.0f ) out.at[i].orientation = limen::quaternion::normalize( out.at[i].orientation );
			if ( w.z > 0.0f ) out.at[i].scale = out.at[i].scale / w.z;
		}
	}
	// a pose laid on its joints' by `weight`: mixed toward, or (additive: Source's delta sequences) moved by and turned by, before what each has (in
	// its parent's space) or after it (`local`, in its own: Source's STUDIO_POST)
	void compose( limen::Animator& animator, const Pose& pose, float whole, bool additive, bool local, const limen::stl::vector<float>& weights ) {
		for ( size_t i = 0; i < animator.joints.size() && i < pose.at.size(); ++i ) {
			auto& joint = animator.joints[i].pose;
			const auto& given = pose.at[i];
			const auto& w = pose.weights[i];
			const int32_t node = animator.joints[i].node;
			const float weight = whole * ( 0 <= node && (size_t) node < weights.size() ? weights[node] : 1.0f );
			if ( weight <= 0.0f ) continue;
			if ( w.x > 0.0f ) joint.position = additive ? joint.position + given.position * weight : limen::vector::mix( joint.position, given.position, weight );
			if ( w.y > 0.0f ) {
				if ( !additive ) joint.orientation = limen::quaternion::normalize( limen::quaternion::slerp( joint.orientation, given.orientation, weight ) );
				else {
					const auto turn = limen::quaternion::slerp( pod::Quaternion<>{ 0, 0, 0, 1 }, given.orientation, weight );
					joint.orientation = limen::quaternion::normalize( local ? limen::quaternion::multiply( joint.orientation, turn ) : limen::quaternion::multiply( turn, joint.orientation ) );
				}
			}
			if ( w.z > 0.0f && !additive ) joint.scale = limen::vector::mix( joint.scale, given.scale, weight );
		}
	}
	// how much of a layer plays at a share of its clip's length: in from `start` to `peak`, out from `tail` to `end`, along a spline where eased
	// (Source's autolayer weights); none of them: wholly
	float layerWeight( const pod::clip::Layer& layer, float share ) {
		if ( layer.start == layer.end ) return 1.0f;
		if ( share < layer.start || share >= layer.end ) return 0.0f;
		float s = 1.0f;
		if ( share < layer.peak && layer.start != layer.peak ) s = ( share - layer.start ) / ( layer.peak - layer.start );
		else if ( share > layer.tail && layer.end != layer.tail ) s = ( layer.end - share ) / ( layer.end - layer.tail );
		if ( layer.eased ) s = s * s * ( 3.0f - 2.0f * s );
		return std::clamp( s, 0.0f, 1.0f );
	}
	// a clip laid on its joints at a share of its length by `weight`, then what plays along with it: a plain clip wholly is sampled straight on
	void applyClip( limen::Object& root, limen::Animator& animator, const limen::stl::string& prefix, pod::Animation& clip, float share, float weight, int depth ) {
		if ( depth > DEEPEST ) return;
		if ( clip.grid.cells.empty() && !clip.additive && weight >= 1.0f && clip.weights.empty() ) ::sample( animator, clip, clip.start + share * std::max( 0.0f, clip.end - clip.start ) );
		else {
			auto& pose = ::scratch( depth );
			::poseOf( root, animator, prefix, clip, share, pose );
			::compose( animator, pose, weight, clip.additive, clip.local, clip.weights );
		}
		if ( clip.layers.empty() ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		for ( const auto& layer : clip.layers ) {
			const float w = ::layerWeight( layer, share ) * weight;
			if ( w <= 1.0e-4f ) continue;
			const auto name = prefix + layer.clip;
			auto found = resources.animations.map.find( name );
			if ( found == resources.animations.map.end() ) continue;
			::readClip( root, name, found->second );
			::applyClip( root, animator, prefix, found->second, share, w, depth + 1 );
		}
	}
	limen::stl::string prefixOf( limen::Object& root ) { const auto& key = limen::graph::modelOf( root ).key; return key.empty() ? key : key + ":"; }

	// each player at its own time; a frozen skin's waits
	void updatePlayers( limen::Object& root, limen::Animator& animator, float delta ) {
		if ( animator.players.empty() ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		// per skin: one of its nodes is frozen
	#if LIMEN_ENV_DREAMCAST
		static limen::stl::vector<uint8_t> frozen;
	#else
		static thread_local limen::stl::vector<uint8_t> frozen;
	#endif
		const auto& skins = limen::graph::modelOf( root ).skins;
		frozen.assign( skins.size(), 0 );
		if ( const auto* instance = limen::graph::instanceOf( std::as_const( root ) ) ) for ( const auto& skinned : animator.skinned ) {
			auto* entity = instance->entityOf( animator.joints[skinned.joint].node );
			if ( entity && entity->frozen() && (size_t) skinned.skin < frozen.size() ) frozen[skinned.skin] = 1;
		}
		for ( auto& player : animator.players ) {
			if ( 0 <= player.skin && (size_t) player.skin < frozen.size() && frozen[player.skin] ) continue;
			auto it = resources.animations.map.find( player.name );
			if ( it == resources.animations.map.end() ) continue;
			auto& animation = it->second;
			::readClip( root, player.name, animation );
			player.time += delta * player.speed;
			// (a one-off done: what it loops after it, from its start)
			if ( !player.loop && !player.then.empty() && player.time >= animation.end ) {
				if ( auto next = resources.animations.map.find( player.then ); next != resources.animations.map.end() ) {
					player.name = player.then; player.then.clear(); player.loop = true; player.time = 0.0f;
					::readClip( root, player.name, next->second );
					::sample( animator, next->second, 0.0f );
					for ( auto& skinned : animator.skinned ) if ( skinned.skin == player.skin ) skinned.sent = 0;
					continue;
				}
			}
			if ( animation.end > 0.0f ) player.time = player.loop ? std::fmod( player.time, animation.end ) : std::min( player.time, animation.end );
			::sample( animator, animation, player.time );
			for ( auto& skinned : animator.skinned ) if ( skinned.skin == player.skin ) skinned.sent = 0;
		}
	}
}

namespace {
	// the joint of a node's entity, NULL if it is none
	limen::Animator::Joint* jointOfEntity( const limen::Object& entity ) {
		const auto* part = entity.getComponentPointer<limen::graph::Part>();
		const int32_t index = part && part->root ? limen::graph::nodeIn( *part->root, entity ) : -1;
		return index >= 0 ? limen::animator::jointOf( limen::animator::of( *part->root ), index ) : nullptr;
	}
}
bool limen::animator::letGo( limen::Object& entity ) {
	auto* joint = ::jointOfEntity( entity );
	if ( !joint || !joint->holding ) return false;
	joint->holding = false;
	joint->giving = false; // the entity's current transform is not a hold; the next update gives it the bone's
	return true;
}
bool limen::animator::holding( limen::Object& entity ) {
	const auto* joint = ::jointOfEntity( entity );
	return joint && joint->holding;
}

namespace {
	bool boneOf( const limen::graph::Model& model, int32_t node ) { return 0 <= node && node < (int32_t) model.bones.size() && model.bones[node]; }
	// its own description says no more than its name, place and ID
	bool plain( const limen::description::Description* d ) {
		return !d || ( d->type.empty() && d->prefabs.empty() && d->behaviors.empty() && d->values.empty() && d->anchor.empty() && !d->flags && d->assets.empty() && d->children.empty() && d->deltas.empty() && d->entities.empty() && d->pending.empty() );
	}
	// whether a node is a bone, its children first; each node once
	bool markBones( const limen::graph::Model& model, const limen::stl::vector<uint8_t>& joints, limen::stl::vector<uint8_t>& seen, limen::stl::vector<uint8_t>& bones, int32_t index ) {
		if ( index < 0 || index >= (int32_t) bones.size() || seen[index] ) return false;
		seen[index] = 1;
		const auto& node = model.nodes[index];
		bool under = true;
		for ( const auto child : node.children ) under = ::markBones( model, joints, seen, bones, child ) && under;
		bones[index] = joints[index] && node.mesh < 0 && ::plain( node.description ) && under;
		return bones[index];
	}
}
limen::stl::vector<uint8_t> limen::animator::bonesOf( const limen::graph::Model& model, const limen::graph::Resources& resources ) {
	if ( model.skins.empty() ) return {};
	const int32_t count = (int32_t) model.nodes.size();
	limen::stl::vector<uint8_t> joints( count, 0 ), seen( count, 0 ), bones( count, 0 );
	for ( const auto& name : model.skins ) if ( const auto found = resources.skins.map.find( name ); found != resources.skins.map.end() ) for ( const auto joint : found->second.joints ) if ( 0 <= joint && joint < count ) joints[joint] = 1;
	for ( const auto index : model.root.children ) ::markBones( model, joints, seen, bones, index );
	return bones;
}
bool limen::animator::bare( const limen::Object& root, int32_t node ) {
	const auto& model = limen::graph::modelOf( root );
	if ( !::boneOf( model, node ) ) return false;
	const auto* animator = root.getComponentPointer<limen::Animator>();
	limen::stl::vector<int32_t> below{ node };
	while ( !below.empty() ) {
		const int32_t at = below.back();
		below.pop_back();
		if ( !limen::graph::deltasOf( root, at ).empty() ) return false;
		const int32_t joint = animator && at < (int32_t) animator->jointOf.size() ? animator->jointOf[at] : -1;
		if ( joint >= 0 && ( animator->joints[joint].asks || animator->joints[joint].holding ) ) return false;
		for ( const auto child : model.nodes[at].children ) if ( child != at && ::boneOf( model, child ) ) below.emplace_back( child );
	}
	return true;
}
limen::Object* limen::animator::attach( limen::Object& root, int32_t node, uint8_t ask ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance || !instance->model ) return NULL;
	auto* animator = limen::animator::of( root );
	if ( auto* joint = limen::animator::jointOf( animator, node ) ) joint->asks |= ask;
	if ( auto* entity = instance->entityOf( node ) ) return entity;
	const auto& model = *instance->model;
	if ( !::boneOf( model, node ) || !limen::animator::jointOf( animator, node ) || instance->hold.released || limen::graph::despawned( root, node ) || limen::graph::gone( root, node ) ) return NULL;
	const int32_t up = model.nodes[node].parent;
	auto* parent = 0 <= up && up != node ? limen::animator::attach( root, up, 0 ) : &root; // kept while this is under it
	if ( !parent ) return NULL;
	auto& entity = *new limen::Object;
	parent->addChild( entity );
	limen::graph::setEntity( root, node, &entity );
	limen::graph::make( root, node, entity );
	// at its pose, unless a delta places it: held there as it starts
	auto& joint = *limen::animator::jointOf( animator, node );
	auto& transform = entity.getComponent<pod::Transform<>>();
	if ( limen::graph::deltasOf( root, node ).empty() ) { transform.position = joint.pose.position; transform.orientation = joint.pose.orientation; transform.scale = joint.pose.scale; }
	joint.given = transform;
	joint.giving = true;
	if ( parent->isValid() ) entity.initialize();
	limen::scene::invalidateGraphs();
	return &entity;
}
void limen::animator::detach( limen::Object& root, int32_t node, uint8_t ask ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance || !instance->model ) return;
	auto* animator = limen::animator::of( root );
	if ( auto* joint = limen::animator::jointOf( animator, node ) ) joint->asks &= ~ask;
	const auto& model = *instance->model;
	// it, then each above it made for it
	for ( int32_t at = node; ::boneOf( model, at ); ) {
		auto* joint = limen::animator::jointOf( animator, at );
		auto* entity = instance->entityOf( at );
		if ( !joint || !entity || joint->asks || joint->holding || entity->hasComponent<pod::PhysicsBody>() || !entity->getChildren().empty() || !limen::graph::deltasOf( root, at ).empty() ) return;
		limen::graph::setEntity( root, at, NULL ); // not the game taking it out: no `gone`
		entity->getComponent<limen::graph::Part>().root = NULL;
		joint->giving = false;
		entity->queueDeletion();
		const int32_t up = model.nodes[at].parent;
		at = up != at ? up : -1;
	}
}
limen::Object* limen::animator::anchor( limen::Object& root, int32_t node, limen::Object& anchored ) {
	auto* joint = limen::animator::jointOf( limen::animator::of( root ), node );
	const size_t uid = anchored.uid(), rootUid = root.uid();
	if ( !joint || !uid ) return NULL;
	auto* bone = limen::animator::attach( root, node, limen::animator::ANCHOR );
	if ( !bone || std::find( joint->anchored.begin(), joint->anchored.end(), uid ) != joint->anchored.end() ) return bone;
	joint->anchored.emplace_back( uid );
	// let go with the last entity anchored to it
	anchored.addHook( "entity:Destroy.%UID%", [rootUid, node, uid]() {
		auto* owner = limen::Entity::find( rootUid );
		auto* held = owner ? limen::animator::jointOf( limen::animator::of( owner->as<limen::Object>() ), node ) : NULL;
		if ( !held ) return;
		std::erase( held->anchored, uid );
		if ( held->anchored.empty() ) limen::animator::detach( owner->as<limen::Object>(), node, limen::animator::ANCHOR );
	} );
	return bone;
}
void limen::animator::anchorAll( limen::Object& root ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance || !instance->model || !limen::animator::of( root ) ) return;
	const auto& model = *instance->model;
	for ( int32_t index = 0; index < (int32_t) model.nodes.size(); ++index ) {
		auto* entity = instance->entityOf( index );
		const auto* origin = entity ? limen::description::originOf( *entity ) : NULL;
		if ( !origin || !entity->hasComponent<pod::Transform<>>() ) continue;
		for ( const auto* layer : origin->layers() ) {
			if ( layer->anchor.empty() ) continue;
			const auto* target = limen::graph::find( model, layer->anchor );
			const int32_t at = target ? (int32_t) ( target - model.nodes.data() ) : -1;
			auto& transform = entity->getComponent<pod::Transform<>>();
			if ( at < 0 || at == index ) continue;
			if ( auto* placed = instance->entityOf( at ); placed && transform.reference == &placed->getComponent<pod::Transform<>>() ) continue; // placed as it was made
			if ( auto* bone = limen::animator::anchor( root, at, *entity ) ) transform = limen::transform::reference( transform, bone->getComponent<pod::Transform<>>(), ( layer->transformSet & limen::description::Description::REORIENT ) != 0 );
		}
	}
}
pod::Matrix4f limen::animator::worldOf( limen::Object& root, int32_t node ) {
	const auto placed = []( limen::Object& entity ) { return limen::transform::model( limen::transform::flatten( entity.getComponent<pod::Transform<>>() ) ); };
	const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
	if ( auto* entity = instance ? instance->entityOf( node ) : NULL ) return placed( *entity );
	auto* animator = limen::animator::of( root );
	const auto* joint = limen::animator::jointOf( animator, node );
	if ( !joint ) return placed( root );
	for ( int32_t at = joint->parent; at >= 0 && instance; at = animator->joints[at].parent ) {
		auto* above = instance->entityOf( animator->joints[at].node );
		if ( above ) return placed( *above ) * limen::matrix::inverse( limen::animator::world( animator, animator->joints[at].node ) ) * limen::animator::world( animator, node );
	}
	return placed( root ) * limen::animator::world( animator, node );
}

void limen::animator::override( limen::Object& root ) {
	auto* animator = limen::animator::of( root );
	if ( !animator ) return;

	animator->blend.a = 0;
	animator->blend.map.clear();
	// each joint's current pose by node, faded from; with nothing queued, toward the described rest (a queued clip's: its pose as it plays, update)
	const bool toNeutralPose = animator->sequence.empty();
	for ( const auto& joint : animator->joints ) {
		auto& blend = animator->blend.map[joint.node];
		blend.first = blend.second = joint.pose;
		if ( toNeutralPose ) blend.second = joint.rest;
	}
}
void limen::animator::setParameter( limen::Object& root, const limen::stl::string& name, float value ) {
	if ( auto* animator = limen::animator::of( root ) ) animator->parameters[name] = value;
}
float limen::animator::parameter( limen::Object& root, const limen::stl::string& name ) {
	const auto* animator = limen::animator::of( root );
	if ( !animator ) return 0.0f;
	const auto found = animator->parameters.find( name );
	return found != animator->parameters.end() ? found->second : 0.0f;
}

void limen::animator::animate( limen::Object& root, const limen::stl::string& _name, float speed, bool immediate ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

	if ( !limen::graph::skinned( root ) ) return;
	auto* animator = limen::animator::of( root );
	if ( !animator ) return;
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	limen::stl::string name = key + _name;

	if ( resources.animations.map.count( name ) > 0 ) {
		::readClip( root, name, resources.animations.map[name] );

		// if already playing, ignore it
		auto& sequence = animator->sequence;
		if ( !sequence.empty() && sequence.front() == name ) return;
		if ( immediate ) {
			animator->then.clear();
			while ( !sequence.empty() ) {
				// unload
				if ( limen::graph::streamsOf( root ).animations ) ::unloadAnimation( root, sequence.front() );
				sequence.pop();
			}
		}
		bool empty = sequence.empty();
		sequence.emplace(name);
		if ( empty ) limen::animator::override( root );
		animator->speed = speed;
	}
}

bool limen::animator::play( limen::Object& root, const limen::stl::string& clip, const limen::stl::string& then, float speed, bool blended, bool hold, float from ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	if ( !limen::graph::skinned( root ) ) return false;
	auto* animator = limen::animator::of( root );
	if ( !animator ) return false;
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const limen::stl::string name = key + clip, after = then.empty() ? limen::stl::string() : key + then;
	if ( resources.animations.map.count( name ) == 0 ) return false;
	auto& sequence = animator->sequence;
	while ( !sequence.empty() ) {
		if ( limen::graph::streamsOf( root ).animations && sequence.front() != name && sequence.front() != after ) ::unloadAnimation( root, sequence.front() );
		sequence.pop();
	}
	::readClip( root, name, resources.animations.map[name] );
	sequence.emplace( name );
	const bool loops = after == name;
	if ( !after.empty() && !loops && resources.animations.map.count( after ) ) {
		::readClip( root, after, resources.animations.map[after] );
		sequence.emplace( after );
	}
	animator->then = loops || resources.animations.map.count( after ) ? after : limen::stl::string();
	animator->loop = loops;
	animator->hold = hold && animator->then.empty();
	animator->timed.clear(); // (its clock starts again)
	if ( from > 0.0f ) { animator->timed = name; animator->time = std::min( from, resources.animations.map[name].end ); }
	animator->speed = speed;
	if ( blended ) limen::animator::override( root );
	else { animator->blend.a = -std::numeric_limits<float>::max(); animator->blend.map.clear(); }
	return true;
}
bool limen::animator::follow( limen::Object& root, const limen::stl::string& then, bool hold ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto* animator = limen::animator::of( root );
	if ( !animator || animator->sequence.empty() ) return false;
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const limen::stl::string after = then.empty() ? limen::stl::string() : key + then;
	auto& sequence = animator->sequence;
	const auto now = sequence.front();
	if ( animator->loop ) return false; // (what loops is no clip played once)
	while ( !sequence.empty() ) sequence.pop();
	sequence.emplace( now );
	if ( !after.empty() && after != now && resources.animations.map.count( after ) ) {
		::readClip( root, after, resources.animations.map[after] );
		sequence.emplace( after );
	}
	animator->then = resources.animations.map.count( after ) ? after : limen::stl::string();
	animator->hold = hold && animator->then.empty();
	return true;
}
bool limen::animator::playOn( limen::Object& root, int32_t skin, const limen::stl::string& clip, bool loop, float time, const limen::stl::string& then ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto* animator = limen::animator::of( root );
	if ( !animator || skin < 0 ) return false;
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const limen::stl::string name = key + clip;
	auto found = resources.animations.map.find( name );
	if ( found == resources.animations.map.end() ) return false;
	::readClip( root, name, found->second );
	auto& players = animator->players;
	players.erase( std::remove_if( players.begin(), players.end(), [&]( const auto& player ) { return player.skin == skin; } ), players.end() );
	const auto after = then.empty() || loop ? limen::stl::string() : key + then;
	if ( !after.empty() ) if ( auto next = resources.animations.map.find( after ); next != resources.animations.map.end() ) ::readClip( root, after, next->second );
	players.emplace_back( limen::Animator::Player{ .name = name, .skin = skin, .speed = 1, .time = std::max( 0.0f, time ), .loop = loop, .then = after } );
	return true;
}
bool limen::animator::followOn( limen::Object& root, int32_t skin, const limen::stl::string& then ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto* animator = limen::animator::of( root );
	if ( !animator || skin < 0 ) return false;
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const auto after = key + then;
	auto next = resources.animations.map.find( after );
	if ( next == resources.animations.map.end() ) return false;
	for ( auto& player : animator->players ) {
		if ( player.skin != skin ) continue;
		const auto playing = resources.animations.map.find( player.name );
		if ( player.loop || playing == resources.animations.map.end() || player.time >= playing->second.end ) return false;
		::readClip( root, after, next->second );
		player.then = after;
		return true;
	}
	return false;
}
float limen::animator::length( limen::Object& root, const limen::stl::string& clip ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const auto found = resources.animations.map.find( key + clip );
	return found != resources.animations.map.end() ? std::max( 0.0f, found->second.end - found->second.start ) : 0.0f;
}

bool limen::animator::overlay( limen::Object& root, const limen::stl::string& clip, float speed ) {
	if ( clip.empty() || limen::animator::length( root, clip ) <= 0.0f ) return false;
	auto* animator = limen::animator::of( root );
	if ( !animator ) animator = limen::animator::build( root );
	if ( !animator ) return false;
	animator->overlays.emplace_back( limen::Animator::Overlay{ .name = clip, .time = 0.0f, .speed = speed } );
	return true;
}
bool limen::animator::motionOf( limen::Object& root, const limen::stl::string& clip, float time, pod::Vector4f& at ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	limen::stl::string key = limen::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	const auto found = resources.animations.map.find( key + clip );
	if ( found == resources.animations.map.end() || found->second.motion.empty() ) return false;
	const auto& clipped = found->second;
	const auto& motion = clipped.motion;
	const float length = std::max( 0.0f, clipped.end - clipped.start );
	const float share = motion.size() < 2 || length <= 0.0f ? 1.0f : std::clamp( time / length, 0.0f, 1.0f );
	const float place = share * (float) ( motion.size() - 1 );
	const size_t i = std::min( (size_t) place, motion.size() - 1 ), j = std::min( i + 1, motion.size() - 1 );
	const float t = place - (float) i;
	at = motion[i] + ( motion[j] - motion[i] ) * t;
	return true;
}

void limen::animator::update( limen::Object& root, float delta ) {
	// update our instances
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

	// no skins
	if ( !limen::graph::skinned( root ) ) {
		return;
	}
	auto* animator = limen::animator::of( root );

	if ( !animator ) goto UPDATE;
	if ( animator->sequence.empty() ) {
		if ( animator->blend.a >= 0 ) goto OVERRIDE; // a blend to rest continues with nothing queued
		goto UPDATE;
	}
	{ LIMEN_PROFILE_ZONE("graph: sample");
		auto& sequence = animator->sequence;
		limen::stl::string name = sequence.front();
		pod::Animation* animation = &resources.animations.map[name];
		// its own clock; instances share the clip
		auto& time = animator->time;
		if ( animator->timed != name ) { animator->timed = name; time = 0.0f; }
		time += delta * animator->speed;
		// the last, held at its end
		if ( animation->end < time && !animator->loop && animator->hold && sequence.size() == 1 ) time = animation->end;
		else if ( animation->end < time ) {
			time = animator->loop ? time - animation->end : 0;
			// go-to next animation
			if ( !animator->loop ) {
				// unload
				if ( limen::graph::streamsOf( root ).animations ) ::unloadAnimation( root, sequence.front() );
				sequence.pop();

				// out of animations, set to neutral pose
				if ( sequence.empty() ) {
					limen::animator::override( root );
					goto OVERRIDE;
				}
				name = sequence.front();
				animation = &resources.animations.map[name];
				animator->timed = name; time = 0.0f;
				if ( !animator->then.empty() && name == animator->then ) animator->loop = true; // (what a one-shot returns to loops)
			}
		}

		::readClip( root, name, *animation );
		{
			// it, what plays along with it, then what plays over all of it
			const float length = animation->end - animation->start, share = length > 0.0f ? std::clamp( ( time - animation->start ) / length, 0.0f, 1.0f ) : 0.0f;
			const auto prefix = ::prefixOf( root );
			::applyClip( root, *animator, prefix, *animation, share, 1.0f, 0 );
			for ( const auto& always : animator->rigging.animations.layers ) {
				auto found = resources.animations.map.find( prefix + always );
				if ( found == resources.animations.map.end() ) continue;
				::readClip( root, found->first, found->second );
				::applyClip( root, *animator, prefix, found->second, share, 1.0f, 1 );
			}
		}
		if ( animator->blend.a >= 0 ) goto OVERRIDE; // (blended into: the pose it left fading as it plays)
		goto UPDATE;
	}
OVERRIDE:
	{
		// advance the blend, ending on its target: rest with nothing queued, else the clip's pose as it plays
		const bool rest = animator->sequence.empty();
		const float a = std::min( 1.0f, animator->blend.a + delta * animator->blend.speed );
		for ( const auto& [ index, blend ] : animator->blend.map ) {
			auto* joint = limen::animator::jointOf( animator, index );
			if ( !joint ) continue;
			const pod::Transform<> to = rest ? blend.second : joint->pose;
			joint->pose.position = limen::vector::mix( blend.first.position, to.position, a );
			joint->pose.orientation = limen::quaternion::normalize( limen::quaternion::slerp( blend.first.orientation, to.orientation, a ) );
			joint->pose.scale = limen::vector::mix( blend.first.scale, to.scale, a );
		}
		animator->blend.a = a;
		if ( a >= 1 ) {
			animator->blend.a = -std::numeric_limits<float>::max();
			animator->blend.map.clear();
		}
	}
UPDATE:
	if ( animator ) { LIMEN_PROFILE_ZONE("graph: players");
		::updatePlayers( root, *animator, delta );
	}
	// the gestures over it all, each at its own time, faded in and out over its first and last 0.15 s
	if ( animator && !animator->overlays.empty() ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		const auto prefix = ::prefixOf( root );
		for ( auto& overlay : animator->overlays ) {
			overlay.time += delta * overlay.speed;
			auto found = resources.animations.map.find( prefix + overlay.name );
			if ( found == resources.animations.map.end() ) { overlay.time = -1.0f; continue; }
			const float length = std::max( 0.0f, found->second.end - found->second.start );
			if ( overlay.time >= length ) { overlay.time = -1.0f; continue; }
			constexpr float FADE = 0.15f;
			const float weight = std::clamp( std::min( overlay.time / FADE, ( length - overlay.time ) / FADE ), 0.0f, 1.0f );
			::readClip( root, found->first, found->second );
			::applyClip( root, *animator, prefix, found->second, length > 0.0f ? overlay.time / length : 0.0f, std::min( weight, 0.999f ), 1 );
		}
		std::erase_if( animator->overlays, []( const auto& overlay ) { return overlay.time < 0.0f; } );
	}
	if ( animator ) for ( const auto& [ node, turn ] : animator->turns ) {
		// what the clips gave it this pass, else what it had before it was turned last
		auto* joint = limen::animator::jointOf( animator, node );
		if ( !joint ) continue;
		const auto& pose = joint->pose.orientation;
		if ( pose.x != joint->turned.x || pose.y != joint->turned.y || pose.z != joint->turned.z || pose.w != joint->turned.w ) joint->unturned = pose;
		joint->pose.orientation = limen::quaternion::multiply( turn, joint->unturned );
		joint->turned = joint->pose.orientation;
	}
	if ( animator ) for ( const auto& [ node, move ] : animator->moves ) {
		auto* joint = limen::animator::jointOf( animator, node );
		if ( !joint ) continue;
		const auto& at = joint->pose.position;
		if ( at.x != joint->moved.x || at.y != joint->moved.y || at.z != joint->moved.z ) joint->unmoved = at;
		joint->pose.position = joint->unmoved + move;
		joint->moved = joint->pose.position;
	}
	{ LIMEN_PROFILE_ZONE("graph: rig");
		const bool holding = ::takeHolds( root, animator );
		limen::animator::solveRig( root, delta );
		::givePoses( root, animator, holding );
	}
	{ LIMEN_PROFILE_ZONE("graph: joints");
		if ( animator ) {
			limen::animator::next( *animator );
			const auto inverseRoot = ::inverseRootOf( root );
			if ( const auto* instance = limen::graph::instanceOf( std::as_const( root ) ) ) for ( auto& skinned : animator->skinned ) ::updateSkin( root, *animator, *instance, skinned, inverseRoot );
		}
	}
}

namespace {
	// a skin's joints: node inverse world, joint world, joint inverse bind
	void updateSkin( limen::Object& root, limen::Animator& animator, const limen::graph::Instance& instance, limen::Animator::Skinned& skinned, const pod::Matrix4f& inverseRoot ) {
		const auto& skins = limen::graph::modelOf( root ).skins;
		if ( !( 0 <= skinned.skin && skinned.skin < skins.size() ) ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		auto& skinName = skins[skinned.skin];
		auto& skin = resources.skins[skinName];

		const int32_t skinnedNode = animator.joints[skinned.joint].node;
		const auto object = limen::graph::objectOf( instance.entityOf( skinnedNode ) );
		if ( !object ) return;
		// a pose does not move, unless a sequence or a blend moves it (players and the rig say so themselves); a new object (a respawn's) is given it
		// (one of its joints turned or moved: Animator::turns, moves)
		const bool adjusted = ( !animator.turns.empty() || !animator.moves.empty() ) && std::any_of( skin.joints.begin(), skin.joints.end(), [&]( int32_t node ) { return animator.turns.count( node ) || animator.moves.count( node ); } );
		if ( skin.posed && skinned.sent == object && animator.sequence.empty() && animator.blend.a < 0 && !animator.rig.active && !adjusted ) return;
		const pod::Matrix4f inverseTransform = limen::matrix::inverse( limen::animator::world( &animator, skinnedNode ) );
		STATIC_THREAD_LOCAL(limen::stl::vector<pod::Matrix4f>, joints);
		joints.resize( skin.joints.size() );
		const bool posed = skin.posed || animator.rig.active || animator.blend.a >= 0 || !animator.sequence.empty() || !animator.players.empty() || !animator.overlays.empty() || adjusted;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto* entity = instance.entityOf( nodeID );

			bool ragdolled = entity && ( entity->hasComponent<pod::PhysicsBody>() || animator.ragdolled );
			if ( ragdolled ) {
				auto transform = limen::transform::flatten( entity->getComponent<pod::Transform<>>() );
				joints[i] = inverseTransform * ( inverseRoot * limen::transform::model( transform ) ) * skin.inverseBindMatrices[i];
			} else if ( animator.ragdolled ) {
				// no entity: follow the nearest ancestor that has one, by the pose under it; with none, as posed
				const auto* joint = limen::animator::jointOf( &animator, nodeID );
				limen::Object* above = NULL;
				int32_t aboveNode = -1;
				for ( int32_t at = joint ? joint->parent : -1; at >= 0 && !above; at = animator.joints[at].parent ) if ( ( above = instance.entityOf( animator.joints[at].node ) ) ) aboveNode = animator.joints[at].node;
				pod::Matrix4f world = limen::animator::world( &animator, nodeID );
				if ( above ) world = inverseRoot * limen::transform::model( limen::transform::flatten( above->getComponent<pod::Transform<>>() ) ) * limen::matrix::inverse( limen::animator::world( &animator, aboveNode ) ) * world;
				joints[i] = inverseTransform * world * skin.inverseBindMatrices[i];
			} else if ( posed ) {
				joints[i] = inverseTransform * limen::animator::world( &animator, nodeID ) * skin.inverseBindMatrices[i];
			} else {
				joints[i] = limen::matrix::identity();
			}
		}
		limen::renderer::setJoints( object, joints.data(), joints.size() );
		skinned.sent = skin.posed ? object : 0;
	}
}

// separate function in the event something later might need it
limen::stl::vector<pod::Bone> limen::animator::collectBones( limen::Object& root, const pod::Node& node ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto& name = limen::graph::modelOf( root ).skins[node.skin];
	auto& skin = resources.skins[name];

	// posed, in graph space
	auto* animator = limen::animator::of( root );
	const auto at = [&]( int32_t index ) { return limen::matrix::multiply( limen::animator::world( animator, index ), pod::Vector3f{ 0, 0, 0 } ); };
	limen::stl::vector<pod::Bone> bones( limen::graph::modelOf( root ).nodes.size() );
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		const auto* joint = limen::animator::jointOf( animator, nodeID );
		if ( !joint || joint->parent < 0 || (size_t) nodeID >= bones.size() ) continue;
		bones[nodeID] = pod::Bone{ at( animator->joints[joint->parent].node ), at( nodeID ) };
	}
	return bones;
}
limen::stl::vector<pod::OBB> limen::animator::obbFromSkin( limen::Object& root, const pod::Node& node ) {
	const float wThresold = 0.15f;

	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto& meshName = limen::graph::modelOf( root ).meshes[node.mesh];
	auto& skinName = limen::graph::modelOf( root ).skins[node.skin];

	auto& skin = resources.skins[skinName];
	auto& mesh = resources.meshes[meshName];

	limen::stl::vector<pod::AABB> aabbs(skin.joints.size(), {
		pod::Vector3f{ FLT_MAX, FLT_MAX, FLT_MAX },
		pod::Vector3f{-FLT_MAX,-FLT_MAX,-FLT_MAX }
	});

	// iterate through mesh to fetch attributes
	for ( const auto& view : mesh.buffer_views ) {
		auto posView	= view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];

		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = limen::mesh::fetchVertex( view, posView, i );
			auto joints = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = limen::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );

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
				pod::Vector3f localPos = limen::matrix::multiply( skin.inverseBindMatrices[jointID], pos );

				aabbs[jointID].min = limen::vector::min( aabbs[jointID].min, localPos );
				aabbs[jointID].max = limen::vector::max( aabbs[jointID].max, localPos );
			}
		}
	}

	limen::stl::vector<pod::OBB> bounds(skin.joints.size());
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto& aabb = aabbs[i];
		bounds[i] = pod::OBB{
			.center = (aabb.max + aabb.min) * 0.5f,
			.extent = limen::vector::abs(aabb.max - aabb.min) * 0.5f,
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

	// restitution from vphysics elasticity, surfaceproperties.txt with flesh 0.25: the two bodies' multiply, so each gives its square root
	float restitutionOf( const limen::stl::string& surfaceprop ) {
		static const limen::stl::unordered_map<limen::stl::string, float> elasticity = {
			{ "player", 0.001f }, { "wood", 0.1f }, { "solidmetal", 0.1f }, { "ice", 0.1f }, { "concrete", 0.2f }, { "rubber", 0.2f }, { "tile", 0.3f }, { "carpet", 0.01f }, { "dirt", 0.01f }, { "metal", 0.25f },
		};
		auto it = elasticity.find( surfaceprop );
		return std::sqrt( it != elasticity.end() ? it->second : 0.25f ); // flesh and everything else: the default
	}

	// a ragdoll hull mesh of the root's holder, by model and joint: one for every instance of the model, each holding it until released
	limen::Mesh* hullMesh( limen::Object& root, const limen::stl::string& joint, const pod::rig::Hull& hull, const pod::Vector3f& center ) {
		const size_t count = hull.points.size() / 3;
		if ( count < 4 || count > 65535 || hull.indices.size() < 12 ) return NULL;
		const auto& model = limen::graph::modelOf( root );
		const auto key = model.uri + "|" + model.key + "|hull|" + joint;
		auto& instance = *limen::graph::instanceOf( root );
		const bool held = std::find( instance.hulls.begin(), instance.hulls.end(), key ) != instance.hulls.end();
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		std::lock_guard<std::mutex> lock( *resources.mutex );
		if ( auto found = resources.meshes.map.find( key ); found != resources.meshes.map.end() ) {
			if ( !held ) { resources.meshes.share( key ); instance.hulls.emplace_back( key ); }
			return &found->second;
		}

		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( size_t i = 0; i < count; ++i ) {
			pod::Vector3f p = { hull.points[i * 3 + 0], hull.points[i * 3 + 1], hull.points[i * 3 + 2] };
			vertices.emplace_back( pod::Vertex_3F2F{ p - center, pod::Vector2f{} } );
		}
		limen::stl::vector<uint16_t> indices;
		for ( const auto index : hull.indices ) indices.emplace_back( (uint16_t) index );
		auto& mesh = resources.meshes[key];
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		instance.hulls.emplace_back( key );
		return &mesh;
	}

	// which joints get a body and which body each follows
	struct Rig {
		limen::stl::vector<bool> hasBody; // per joint of the skin
		limen::stl::vector<int32_t> owner;
		limen::stl::vector<int32_t> parent;
		limen::stl::vector<pod::Vector3f> origin;
	};
	// a skin joint's name, from its Animator joint
	const limen::stl::string& nameOf( limen::Animator& animator, int32_t node ) {
		static const limen::stl::string none;
		const auto* joint = limen::animator::jointOf( &animator, node );
		return joint ? joint->name : none;
	}

	Rig makeRig( limen::Animator& animator, const pod::Skin& skin, const pod::rig::Ragdoll& described ) {
		Rig rig;
		const size_t count = skin.joints.size();

		// the skin's joint by the Animator's
		limen::stl::vector<int32_t> inSkin( animator.joints.size(), -1 );
		for ( size_t i = 0; i < count; ++i ) if ( const auto* joint = limen::animator::jointOf( &animator, skin.joints[i] ) ) inSkin[joint - animator.joints.data()] = (int32_t) i;

		rig.hasBody.assign( count, true );
		if ( !described.bodies.empty() ) {
			limen::stl::unordered_set<limen::stl::string> named;
			for ( const auto& body : described.bodies ) named.insert( body.name );
			size_t found = 0;
			for ( size_t i = 0; i < count; ++i ) {
				rig.hasBody[i] = named.count( ::nameOf( animator, skin.joints[i] ) ) > 0;
				found += rig.hasBody[i] ? 1 : 0;
			}
			if ( found == 0 ) {
				LIMEN_MSG_WARNING( "Ragdoll description names no joint of the skin, every joint gets a body" );
				rig.hasBody.assign( count, true );
			}
		}

		// the nearest joint with a body at or above a node
		auto above = [&]( int32_t nodeID, bool includingSelf ) {
			const auto* self = limen::animator::jointOf( &animator, nodeID );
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
			rig.origin[i] = limen::matrix::multiply( limen::matrix::inverse( skin.inverseBindMatrices[i] ), pod::Vector3f{ 0, 0, 0 } );
		}
		return rig;
	}

	limen::stl::vector<LimbShape> limbShapes( limen::Object& root, const pod::Node& node, const Rig& rig ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		auto& skin = resources.skins[limen::graph::modelOf( root ).skins[node.skin]];
		auto& mesh = resources.meshes[limen::graph::modelOf( root ).meshes[node.mesh]];

		// each body's vertices in its joint's space, by the joint weighting the vertex most
		limen::stl::vector<limen::stl::vector<pod::Vector3f>> vertices( skin.joints.size() );
		for ( const auto& view : mesh.buffer_views ) {
			auto posView = view["position"];
			auto jointsView = view["joints"];
			auto weightView = view["weights"];
			for ( auto i = 0; i < view.vertex.count; ++i ) {
				auto pos = limen::mesh::fetchVertex( view, posView, i );
				auto joints = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
				auto weights = limen::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
				int best = -1; float most = 0.0f;
				for ( auto w = 0; w < 4; ++w ) if ( weights[w] > most ) { most = weights[w]; best = w; }
				if ( best == -1 || joints[best] >= skin.joints.size() ) continue;
				int32_t owner = rig.owner[joints[best]];
				if ( owner < 0 ) continue;
				vertices[owner].emplace_back( limen::matrix::multiply( skin.inverseBindMatrices[owner], pos ) );
			}
		}

		limen::stl::vector<LimbShape> shapes( skin.joints.size() );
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
				towards += limen::matrix::multiply( skin.inverseBindMatrices[i], rig.origin[c] );
				++children;
			}
			if ( children > 0 ) towards = towards / (float) children;

			if ( !shape.skinned ) {
				// nothing follows this joint: a short stub towards its child joints, that collides with nothing
				shape.end = towards;
				shape.radius = std::max( limen::vector::norm( shape.end ) * 0.15f, 0.01f );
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
				pod::Vector3f next = limen::matrix::multiply( c, guess );
				float n = limen::vector::norm( next );
				if ( n < 1.0e-12f ) break;
				guess = next / n;
			}
			axis = guess;
			// which way along it: towards the child joints when there are some
			if ( limen::vector::dot( towards, axis ) < 0.0f || ( limen::vector::norm( towards ) < 1.0e-5f && limen::vector::dot( mean, axis ) < 0.0f ) ) axis = axis * -1.0f;

			float lo = FLT_MAX, hi = -FLT_MAX;
			limen::stl::vector<float> distances;
			distances.reserve( points.size() );
			for ( auto& p : points ) {
				auto d = p - mean;
				float t = limen::vector::dot( d, axis );
				lo = std::min( lo, t ); hi = std::max( hi, t );
				distances.emplace_back( limen::vector::norm( d - axis * t ) );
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

void limen::animator::rigRagdoll( limen::Object& root, const pod::Node& node, bool start ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto& name = limen::graph::modelOf( root ).skins[node.skin];
	auto& skin = resources.skins[name];
	auto* animator = limen::animator::of( root );
	const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
	if ( !animator || !instance ) return;

	const auto& described = animator->rigging.ragdoll;
	auto rig = ::makeRig( *animator, skin, described );
	auto shapes = ::limbShapes( root, node, rig );

	// described bodies and joint limits by joint name; a limit is keyed by its child joint
	limen::stl::unordered_map<limen::stl::string, const pod::rig::Body*> bodyByJoint;
	limen::stl::unordered_map<limen::stl::string, pod::Vector<float, 6>> limits;
	for ( const auto& body : described.bodies ) bodyByJoint[body.name] = &body;
	const bool hulls = described.hulls;
	for ( const auto& constraint : described.constraints ) {
		auto& l = limits[constraint.child];
		for ( auto k = 0; k < 6; ++k ) l[k] = constraint.limits[k];
	}

	LIMEN_MSG_DEBUG_IN( Asset, "Ragdoll: {} joints, {} with a body ({} bodies and {} limits described)", skin.joints.size(), std::count( rig.hasBody.begin(), rig.hasBody.end(), true ), bodyByJoint.size(), limits.size() );

	// on load, the starting pose can be a frame of one of its animations; a ragdoll enabled at runtime starts from the current pose
	// it goes to the joint, which a bone with no entity is drawn by, and to its entity where it has one
	const auto pose = [&]( int32_t nodeID, const auto& put ) {
		auto* joint = limen::animator::jointOf( animator, nodeID );
		auto* entity = instance->entityOf( nodeID );
		if ( joint ) put( joint->pose );
		if ( entity ) put( entity->getComponent<pod::Transform<>>() );
		return joint || entity;
	};
	if ( start && !described.animation.empty() ) {
		limen::stl::string key = limen::graph::modelOf( root ).key;
		if ( key != "" ) key += ":";
		auto found = resources.animations.map.find( key + described.animation );
		if ( found == resources.animations.map.end() ) {
			LIMEN_MSG_WARNING( "The ragdoll's start animation is not one of the graph's: {}", described.animation );
		} else {
			::readClip( root, found->first, found->second ); // a streamed clip is read as one played is
			const float time = described.time;
			size_t placed = 0;
			for ( auto& channel : found->second.channels ) {
				auto& sampler = found->second.samplers[channel.sampler];
				if ( sampler.inputs.empty() || sampler.inputs.size() != sampler.outputs.size() || channel.node < 0 || channel.node >= (int32_t) limen::graph::modelOf( root ).nodes.size() ) continue;
				size_t i = 0;
				while ( i + 1 < sampler.inputs.size() && sampler.inputs[i + 1] < time ) ++i;
				const size_t j = std::min( i + 1, sampler.inputs.size() - 1 );
				const float span = sampler.inputs[j] - sampler.inputs[i];
				const float a = span > 1.0e-6f ? std::clamp( ( time - sampler.inputs[i] ) / span, 0.0f, 1.0f ) : 0.0f;
				bool posed = false;
				if ( channel.path == "translation" ) posed = pose( channel.node, [&]( pod::Transform<>& transform ) { transform.position = limen::vector::mix( sampler.outputs[i], sampler.outputs[j], a ); } );
				else if ( channel.path == "rotation" ) posed = pose( channel.node, [&]( pod::Transform<>& transform ) { transform.orientation = limen::quaternion::normalize( limen::quaternion::slerp( sampler.outputs[i], sampler.outputs[j], a ) ); } );
				if ( !posed ) continue;
				++placed;
			}
			LIMEN_MSG_DEBUG_IN( Asset, "Ragdoll starts in {} at {} s: {} of its tracks applied", found->first, time, placed );
		}
	}

	if ( start ) for ( const auto& [ jointName, angles ] : described.pose ) {
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			if ( ::nameOf( *animator, skin.joints[i] ) != jointName ) continue;
			const float rad = (float) M_PI / 180.0f;
			const pod::Vector3f radians = angles * rad;
			pod::Vector3f turn = { radians.y, -radians.z, -radians.x };
			float angle = limen::vector::norm( turn );
			if ( angle < 1.0e-6f ) break;
			pose( skin.joints[i], [&]( pod::Transform<>& transform ) { transform.orientation = limen::quaternion::normalize( limen::quaternion::multiply( transform.orientation, limen::quaternion::axisAngle( turn / angle, angle ) ) ); } );
			break;
		}
	}

	// the bones the bodies go on get their entities, at their poses
	for ( auto i = 0; i < skin.joints.size(); ++i ) if ( rig.hasBody[i] ) limen::animator::attach( root, skin.joints[i], limen::animator::BODY );

	// one body per joint that has one: a capsule for the limb it moves
	// the first bone has one too, a Source pelvis is the root where a glTF's joints hang from an armature node
	limen::stl::vector<pod::PhysicsBody*> bodies( skin.joints.size(), NULL );
	const float density = 1000.0f; // a person is about as dense as water
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		auto nodeID = skin.joints[i];
		auto* jointEntity = instance->entityOf( nodeID );
		if ( !rig.hasBody[i] || !jointEntity ) continue;
		auto& entity = *jointEntity;
		auto& shape = shapes[i];
		static const pod::rig::Body none;
		const auto& jointName = ::nameOf( *animator, nodeID );
		const auto known = bodyByJoint.find( jointName );
		const auto& describedBody = known != bodyByJoint.end() ? *known->second : none;

		// the limb's shape, offset and a hull's points are in the joint's units, which the body's transform scales (pod::Collider)
		float length = limen::vector::distance( shape.start, shape.end );
		float radius = shape.radius;
		auto dir = length > 1.0e-5f ? ( shape.end - shape.start ) / length : pod::Vector3f{ 0, 1, 0 };
		float half = length * 0.5f;
		auto offset = ( shape.start + shape.end ) * 0.5f;
		// as big in the world as its bone's scale there makes it
		const auto scale = limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).scale;
		const bool uniform = scale.x == scale.y && scale.y == scale.z;
		const float worldRadius = impl::scaledRadius( radius, scale ), worldHalf = half * ( uniform ? std::fabs( scale.x ) : limen::vector::norm( dir * scale ) );

		// mass from the model, or volume at density; 0 never moves
		float mass = describedBody.mass;
		if ( mass <= 0.0f ) mass = density * ( (float) M_PI * worldRadius * worldRadius * worldHalf * 2.0f + (4.0f / 3.0f) * (float) M_PI * worldRadius * worldRadius * worldRadius );
		mass = std::max( mass, 0.1f );

		// the file's own hull, its points about the solid's centre of mass, where the body goes
		limen::Mesh* hull = NULL;
		pod::Vector3f hullCenter = {};
		if ( hulls && shape.skinned && !describedBody.hull.points.empty() ) {
			hullCenter = describedBody.hull.center;
			hull = ::hullMesh( root, jointName, describedBody.hull, hullCenter );
			if ( hull ) offset = hullCenter;
		}

		auto& body = limen::physics::create( entity, mass, offset, limen::quaternion::identity() );
		bodies[i] = &body;
		// limbs don't bounce and grip; damping so a joint can sleep
		body.linearDamping = describedBody.damping >= 0.0f ? describedBody.damping : 0.05f;
		body.angularDamping = describedBody.rotdamping >= 0.0f ? describedBody.rotdamping : 0.15f;
		body.material.restitution = describedBody.surfaceprop.empty() ? 0.0f : ::restitutionOf( describedBody.surfaceprop );
		body.material.staticFriction = 0.8f;
		body.material.dynamicFriction = 0.6f;
		body.material.rollingFriction = 0.02f;
		body.material.spinningFriction = 0.01f;
		// a joint no vertex follows, a structural bone, collides with nothing
		if ( !shape.skinned ) limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
		else {
			// limbs collide with the world and other ragdolls, debris with nothing else; with each other per the groups below
			limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_RAGDOLL );
			limen::physics::setColliderMask( body, described.debris ? (uint32_t) pod::Collider::MASK_DEBRIS : (uint32_t) pod::Collider::MASK_RAGDOLL );
		}
		if ( hull ) limen::physics::initialize( body, *hull, true );
		else if ( worldHalf < 0.005f ) limen::physics::initialize( body, pod::Sphere{ radius } );
		else limen::physics::initialize( body, pod::Capsule{ radius, dir * half } );
	}

	// create constraints: a joint holds a limb to its parent at the joint origin, with limits
	const float swingLimit = (float) M_PI * 2.0f / 3.0f, twistLimit = (float) M_PI / 4.0f;
	for ( auto i = 0; i < skin.joints.size(); ++i ) {
		if ( !bodies[i] || rig.parent[i] < 0 || !bodies[rig.parent[i]] ) continue; // no body, or none to hang from

		auto& bodyA = *bodies[rig.parent[i]];
		auto& bodyB = *bodies[i];
		auto tA = limen::transform::flatten( *bodyA.transform );
		auto tB = limen::transform::flatten( *bodyB.transform );

		auto pivot = tB.position; // the joint
		auto along = tB.position - tA.position;
		auto axis = limen::vector::norm( along ) > 1.0e-5f ? limen::vector::normalize( along ) : pod::Vector3f{ 0, 1, 0 };

		auto& constraint = limen::physics::constrain( bodyA, bodyB );
		auto found = limits.find( ::nameOf( *animator, skin.joints[i] ) );
		if ( found == limits.end() ) {
			limen::physics::constrainConeTwist( constraint, pivot, axis, swingLimit, twistLimit );
			continue;
		}
		// limits are degrees about the bone's axes in Source's axes; (x, y, z) -> (-y, z, x) flips each turn
		auto& l = found->second;
		const float rad = (float) M_PI / 180.0f;
		pod::Vector3f lower = { l[2] * rad, -l[5] * rad, -l[1] * rad };
		pod::Vector3f upper = { l[3] * rad, -l[4] * rad, -l[0] * rad };
		auto bind = [&]( int32_t joint ) { return limen::quaternion::fromMatrix( limen::matrix::inverse( skin.inverseBindMatrices[joint] ) ); };
		auto rest = limen::quaternion::multiply( limen::quaternion::inverse( bind( rig.parent[i] ) ), bind( i ) );
		limen::physics::constrainRagdoll( constraint, pivot, lower, upper, &rest );
	}

	// limb collisions: the model's pairs only, all if it has no rules, none for joined ones; 64 bodies a group
	{
		static uint32_t groups = 0;
		limen::stl::vector<int32_t> index( skin.joints.size(), -1 );
		int32_t count = 0;
		for ( size_t i = 0; i < skin.joints.size(); ++i ) if ( bodies[i] ) index[i] = count++;
		const bool grouped = count <= 64;
		// vphysics rule: without rules every limb collides but the ones it's joined to, with rules only the named pairs
		// a model without rules, like glTF, has fitted limbs overlapping at bends
		const limen::stl::string collideMode = !described.selfCollide.empty() ? described.selfCollide : !described.collide.empty() ? "pairs" : "none";
		limen::stl::vector<uint64_t> ignores( skin.joints.size(), collideMode == "all" ? 0ull : ~0ull );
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
			if ( grouped ) limen::physics::setColliderGroup( *bodies[i], groups, (uint32_t) index[i], ignores[i] );
			else limen::physics::setColliderMask( *bodies[i], ( described.debris ? (uint32_t) pod::Collider::MASK_DEBRIS : (uint32_t) pod::Collider::MASK_DYNAMIC ) & ~(uint32_t) pod::Collider::CATEGORY_RAGDOLL );
		}
	}

	animator->ragdolled = true;
}

void limen::animator::rigFollowers( limen::Object& root ) {
	auto* animator = limen::animator::of( root );
	const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
	if ( !animator || !instance || animator->rigging.followers.empty() ) return;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	const auto& bodies = animator->rigging.ragdoll.bodies;
	size_t made = 0;
	for ( const auto& name : limen::graph::modelOf( root ).skins ) for ( auto nodeID : resources.skins[name].joints ) {
		const auto& jointName = ::nameOf( *animator, nodeID );
		if ( std::find( animator->rigging.followers.begin(), animator->rigging.followers.end(), jointName ) == animator->rigging.followers.end() ) continue;
		// (a bone listed with no solid of its own has none: Source's Root)
		const auto described = std::find_if( bodies.begin(), bodies.end(), [&]( const pod::rig::Body& body ) { return body.name == jointName; } );
		if ( described == bodies.end() ) continue;
		auto* hull = ::hullMesh( root, jointName, described->hull, described->hull.center );
		auto* entity = hull ? limen::animator::attach( root, nodeID, limen::animator::BODY ) : NULL;
		if ( !entity || entity->hasComponent<pod::PhysicsBody>() ) continue;
		auto& body = limen::physics::create( *entity, 0.0f, described->hull.center, limen::quaternion::identity() );
		limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_STATIC );
		limen::physics::setColliderMask( body, pod::Collider::MASK_STATIC );
		limen::physics::initialize( body, *hull, true );
		++made;
	}
	LIMEN_MSG_DEBUG_IN( Asset, "{} bodies follow {} of its bones", made, animator->rigging.followers.size() );
}

void limen::animator::ragdoll( limen::Object& root, bool on ) {
	auto* animator = limen::animator::of( root );
	const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
	if ( !animator || !instance || animator->ragdolled == on ) return;
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	if ( on && std::none_of( nodes.begin(), nodes.end(), []( const pod::Node& node ) { return node.skin >= 0 && node.mesh >= 0; } ) ) return; // (nothing to ragdoll)
	// the bodies on its bones go: followers for a ragdoll's, a ragdoll's for followers again
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	for ( const auto& name : limen::graph::modelOf( root ).skins ) for ( auto index : resources.skins[name].joints ) {
		auto* entity = instance->entityOf( index );
		if ( !entity || !entity->hasComponent<pod::PhysicsBody>() ) continue;
		limen::physics::destroy( *entity );
		entity->deleteComponent<pod::PhysicsBody>();
	}
	if ( on ) {
		for ( const auto& node : limen::graph::modelOf( root ).nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) limen::animator::rigRagdoll( root, node, false );
		return;
	}
	for ( auto& joint : animator->joints ) joint.giving = joint.holding = false; // where the bodies left the entities is not a hold
	animator->ragdolled = false;
	for ( auto& skinned : animator->skinned ) skinned.sent = 0;
	// the bones the bodies were on go back to being posed without entities, unless something else is on them
	for ( const auto& name : limen::graph::modelOf( root ).skins ) for ( auto index : resources.skins[name].joints ) limen::animator::detach( root, index, limen::animator::BODY );
	limen::animator::rigFollowers( root );
}
