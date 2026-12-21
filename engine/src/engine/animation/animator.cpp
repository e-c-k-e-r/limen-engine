#include <uf/engine/animation/animator.h>
#include <uf/engine/description/description.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/singletons/pre_main.h>

const uf::property::Table& uf::Animator::Rigging::properties() {
	using Self = uf::Animator::Rigging;
	static const auto table = uf::property::table<Self>( "rigging", {
		UF_PROPERTY( animations.animation, "graph.animations.animation", "animation played" ).effects( ANIMATE ),
		UF_PROPERTY( animations.speed, "graph.animations.speed", "playback speed" ).effects( ANIMATE ),
		UF_PROPERTY( ik, "graph.ik", "IK chains: name, joints, pole, sole, limits" ),
		UF_PROPERTY( springs, "graph.springs", "spring bones: bone, axes, length, gravity, yaw, pitch, along, limits, base, colliders" ),
		UF_PROPERTY( springChains, "graph.springChains", "spring chains: name, bones, stiffness, drag, gravity, radius, colliders" ),
		UF_PROPERTY( colliders, "graph.colliders", "spring colliders: name, node, shape (sphere, capsule), offset, tail, radius, inside" ),
		UF_PROPERTY( rules, "graph.rig.rules", "foot contacts by animation: chain, type, start, peak, tail, end" ),
		UF_PROPERTY( ground.feet, "graph.rig.ground.feet", "IK chains on the ground" ),
		UF_PROPERTY( ground.probe, "graph.rig.ground.probe", "ground probe height, metres" ),
		UF_PROPERTY( ground.margin, "graph.rig.ground.margin", "ground margin, metres" ),
		UF_PROPERTY( ground.rate, "graph.rig.ground.rate", "ground follow rate" ),
		UF_PROPERTY( ground.floor, "graph.rig.ground.floor", "floor height" ),
		UF_PROPERTY( ground.align, "graph.rig.ground.align", "feet align to the ground" ),
		UF_PROPERTY( ground.lock, "graph.rig.ground.lock", "feet lock where they land" ),
		UF_PROPERTY( ground.body, "graph.rig.ground.body", "body moved with the feet; none = theirs" ),
		UF_PROPERTY( ragdoll.bodies, "graph.ragdoll.bodies", "ragdoll bodies by joint: mass, damping, surface, hull" ),
		UF_PROPERTY( ragdoll.constraints, "graph.ragdoll.constraints", "ragdoll joint limits by child" ),
		UF_PROPERTY( ragdoll.hulls, "graph.ragdoll.hulls", "ragdoll bodies of their hulls" ),
		UF_PROPERTY( ragdoll.animation, "graph.ragdoll.animation", "animation a ragdoll starts in" ),
		UF_PROPERTY( ragdoll.time, "graph.ragdoll.time", "its time, seconds" ),
		UF_PROPERTY( ragdoll.pose, "graph.ragdoll.pose", "pose over it, degrees by joint" ),
		UF_PROPERTY( ragdoll.selfCollide, "graph.ragdoll.selfCollide", "bodies that collide: all, none, pairs" ),
		UF_PROPERTY( ragdoll.collide, "graph.ragdoll.collide", "colliding pairs" ),
		UF_PROPERTY( physics.ragdoll, "graph.physics.ragdoll", "skinned meshes are ragdolls" ).effects( RAGDOLL ),
	} );
	return table;
}

namespace {
	// what an older file says, as the table reads it: a spring chain's bone as its node's name
	void upgradeRigging( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "graph" ) || !json["graph"].is_object() || !json["graph"].contains( "springChains" ) ) return;
		auto& chains = json["graph"]["springChains"];
		if ( chains.is_array() ) for ( auto& chain : chains ) {
			if ( !chain.is_object() || !chain.contains( "bones" ) || !chain["bones"].is_array() ) continue;
			for ( auto& bone : chain["bones"] ) if ( bone.is_string() ) { const auto name = bone.get<uf::stl::string>(); bone = ext::json::base_value::object(); bone["node"] = name; }
		}
	}
	// set through the graph's entity (its root's Animator): a change remakes the rig, plays what it says (the playing one keeps going, at the new speed),
	// or rags or unrags it
	static uf::StaticInitialization riggingProperties( []{
		uf::property::Binding binding{ &uf::Animator::Rigging::properties(), []( uf::Entity& entity ) -> void* {
			auto* animator = entity.hasComponent<pod::Graph>() ? uf::animator::of( entity.getComponent<pod::Graph>() ) : nullptr;
			return animator ? (void*) &animator->rigging : nullptr;
		}, []( uf::Entity& entity, const uf::property::Property& property ) {
			auto* graph = entity.hasComponent<pod::Graph>() ? &entity.getComponent<pod::Graph>() : nullptr;
			auto* animator = graph ? uf::animator::of( *graph ) : nullptr;
			if ( animator && ( property.changes & uf::Animator::Rigging::ANIMATE ) ) {
				const auto said = animator->rigging.animations;
				if ( uf::graph::skinned( *graph ) && !said.animation.empty() ) {
					uf::graph::animate( *graph, said.animation, said.speed );
					animator->speed = said.speed;
				}
			} else if ( animator && ( property.changes & uf::Animator::Rigging::RAGDOLL ) ) {
				uf::graph::ragdoll( *graph, animator->rigging.physics.ragdoll );
			} else if ( animator ) animator->rig.stale = true;
			entity.wake();
		}, ::upgradeRigging };
		binding.recorded = false; // (a graph's description, made of its model too)
		uf::property::bind( binding );
	} );

	pod::Matrix4f localOf( const pod::Transform<>& transform ) {
		return uf::matrix::translate( uf::matrix::identity(), transform.position ) * uf::quaternion::matrix( transform.orientation ) * uf::matrix::scale( uf::matrix::identity(), transform.scale );
	}
	// a node's parent (-1: none, itself, or one it is not under: its importer put it in the world's place, as uf::graph::placeOf and its entity have it)
	int32_t parentOf( const pod::Graph& graph, int32_t node ) {
		const auto& nodes = graph.model->nodes;
		const int32_t parent = nodes[node].parent;
		const auto& described = nodes[node].description;
		const bool under = described ? ( described->transformSet & uf::description::Description::REFERENCE ) != 0 : !( graph.importing && graph.importing->absolute.count( node ) );
		return under && parent != node && 0 <= parent && parent < (int32_t) nodes.size() ? parent : -1;
	}
}

uf::Animator* uf::animator::of( pod::Graph& graph ) {
	auto* root = graph.rootEntity;
	return root && root->hasComponent<uf::Animator>() ? &root->getComponent<uf::Animator>() : nullptr;
}

uf::Animator* uf::animator::build( pod::Graph& graph ) {
	if ( !graph.rootEntity ) return nullptr;
	auto& animator = graph.rootEntity->getComponent<uf::Animator>();
	animator = {};
	uf::description::load( uf::graph::layersOf( graph ), uf::Animator::Rigging::properties(), &animator.rigging );
	auto& storage = uf::graph::ofGraph<uf::graph::Resources>( graph );
	const auto& model = *graph.model;
	const int32_t count = (int32_t) model.nodes.size();
	animator.jointOf.assign( count, -1 );
	const auto add = [&]( int32_t node ) { uf::animator::add( graph, animator, node ); };
	for ( int32_t i = 0; i < count; ++i ) if ( model.nodes[i].skin >= 0 && uf::animator::add( graph, animator, i ) ) animator.skinned.emplace_back( uf::Animator::Skinned{ animator.jointOf[i], model.nodes[i].skin } );
	for ( const auto& name : model.skins ) if ( const auto found = storage.skins.map.find( name ); found != storage.skins.map.end() ) for ( const auto joint : found->second.joints ) add( joint );
	for ( const auto& name : model.animations ) if ( const auto found = storage.animations.map.find( name ); found != storage.animations.map.end() ) for ( const auto& channel : found->second.channels ) add( channel.node );
	// its importer's players, each from where its clip was left (Dark's creatures' phases)
	for ( const auto& said : model.players ) {
		auto& player = animator.players.emplace_back();
		player.name = said.name; player.skin = said.skin; player.speed = said.speed; player.loop = said.loop;
		if ( const auto found = storage.animations.map.find( said.name ); found != storage.animations.map.end() ) player.time = found->second.cur;
	}
	return &animator;
}

uf::Animator::Joint* uf::animator::add( pod::Graph& graph, Animator& animator, int32_t node ) {
	const int32_t count = (int32_t) graph.model->nodes.size();
	if ( node < 0 || node >= count ) return nullptr;
	if ( animator.jointOf.size() < (size_t) count ) animator.jointOf.resize( count, -1 );
	// it and what is above it, parents first
	uf::stl::vector<int32_t> chain;
	for ( int32_t at = node; 0 <= at && at < count && animator.jointOf[at] < 0 && chain.size() <= (size_t) count; at = ::parentOf( graph, at ) ) chain.emplace_back( at );
	for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) {
		if ( animator.jointOf[*it] >= 0 ) continue; // (a cycle)
		const int32_t parent = ::parentOf( graph, *it );
		animator.jointOf[*it] = (int32_t) animator.joints.size();
		auto& joint = animator.joints.emplace_back();
		joint.node = *it;
		joint.parent = parent >= 0 ? animator.jointOf[parent] : -1; // made before it
		joint.name = uf::graph::nameOf( graph, *it );
		joint.pose = joint.rest = uf::graph::localOf( graph, *it );
	}
	return uf::animator::jointOf( &animator, node );
}

uf::Animator::Joint* uf::animator::jointOf( Animator* animator, int32_t node ) {
	if ( !animator || node < 0 || node >= (int32_t) animator->jointOf.size() || animator->jointOf[node] < 0 ) return nullptr;
	return &animator->joints[animator->jointOf[node]];
}

pod::Transform<>& uf::animator::pose( Animator* animator, int32_t node ) {
	if ( auto* joint = uf::animator::jointOf( animator, node ) ) return joint->pose;
#if UF_ENV_DREAMCAST
	static pod::Transform<> scratch;
#else
	static thread_local pod::Transform<> scratch;
#endif
	scratch = {};
	return scratch;
}

pod::Matrix4f uf::animator::world( Animator* animator, int32_t node ) {
	if ( !uf::animator::jointOf( animator, node ) ) return uf::matrix::identity();
	auto& joints = animator->joints;
	// up to the nearest joint made this pass (else the top), then down, each one kept
#if UF_ENV_DREAMCAST
	static uf::stl::vector<int32_t> chain;
#else
	static thread_local uf::stl::vector<int32_t> chain;
#endif
	chain.clear();
	int32_t at = animator->jointOf[node];
	for ( ; at >= 0 && joints[at].made != animator->pass; at = joints[at].parent ) chain.emplace_back( at );
	pod::Matrix4f matrix = at >= 0 ? joints[at].world : uf::matrix::identity();
	for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) {
		auto& joint = joints[*it];
		matrix = matrix * ::localOf( joint.pose );
		joint.world = matrix; joint.made = animator->pass;
	}
	return matrix;
}

void uf::animator::next( Animator& animator ) {
	if ( ++animator.pass == 0 ) {
		for ( auto& joint : animator.joints ) joint.made = 0;
		animator.pass = 1;
	}
}
