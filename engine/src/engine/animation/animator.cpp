#include <limen/engine/animation/animator.h>
#include <limen/engine/description/description.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/init/init.h>

const limen::property::Table& limen::Animator::Rigging::properties() {
	using Self = limen::Animator::Rigging;
	static const auto table = limen::property::table<Self>( "rigging", {
		LIMEN_PROPERTY( animations.animation, "graph.animations.animation", "animation played" ).effects( ANIMATE ),
		LIMEN_PROPERTY( animations.speed, "graph.animations.speed", "playback speed" ).effects( ANIMATE ),
		LIMEN_PROPERTY( animations.layers, "graph.animations.layers", "clips over whatever plays, always" ),
		LIMEN_PROPERTY( ik, "graph.ik", "IK chains: name, joints, pole, sole, limits" ),
		LIMEN_PROPERTY( springs, "graph.springs", "spring bones: bone, axes, length, gravity, yaw, pitch, along, limits, base, colliders" ),
		LIMEN_PROPERTY( springChains, "graph.springChains", "spring chains: name, bones, stiffness, drag, gravity, radius, colliders" ),
		LIMEN_PROPERTY( colliders, "graph.colliders", "spring colliders: name, node, shape (sphere, capsule), offset, tail, radius, inside" ),
		LIMEN_PROPERTY( rules, "graph.rig.rules", "foot contacts by animation: chain, type, start, peak, tail, end" ),
		LIMEN_PROPERTY( ground.feet, "graph.rig.ground.feet", "IK chains on the ground" ),
		LIMEN_PROPERTY( ground.probe, "graph.rig.ground.probe", "ground probe height, metres" ),
		LIMEN_PROPERTY( ground.margin, "graph.rig.ground.margin", "ground margin, metres" ),
		LIMEN_PROPERTY( ground.rate, "graph.rig.ground.rate", "ground follow rate" ),
		LIMEN_PROPERTY( ground.floor, "graph.rig.ground.floor", "floor height" ),
		LIMEN_PROPERTY( ground.align, "graph.rig.ground.align", "feet align to the ground" ),
		LIMEN_PROPERTY( ground.lock, "graph.rig.ground.lock", "feet lock where they land" ),
		LIMEN_PROPERTY( ground.body, "graph.rig.ground.body", "body moved with the feet; none = theirs" ),
		LIMEN_PROPERTY( ragdoll.bodies, "graph.ragdoll.bodies", "ragdoll bodies by joint: mass, damping, surface, hull" ),
		LIMEN_PROPERTY( ragdoll.constraints, "graph.ragdoll.constraints", "ragdoll joint limits by child" ),
		LIMEN_PROPERTY( ragdoll.hulls, "graph.ragdoll.hulls", "ragdoll bodies of their hulls" ),
		LIMEN_PROPERTY( ragdoll.animation, "graph.ragdoll.animation", "animation a ragdoll starts in" ),
		LIMEN_PROPERTY( ragdoll.time, "graph.ragdoll.time", "its time, seconds" ),
		LIMEN_PROPERTY( ragdoll.pose, "graph.ragdoll.pose", "pose over it, degrees by joint" ),
		LIMEN_PROPERTY( ragdoll.selfCollide, "graph.ragdoll.selfCollide", "bodies that collide: all, none, pairs" ),
		LIMEN_PROPERTY( ragdoll.collide, "graph.ragdoll.collide", "colliding pairs" ),
		LIMEN_PROPERTY( ragdoll.debris, "graph.ragdoll.debris", "its limbs meet the world and ragdolls alone: no one walks into them, nothing that moves pushes them" ),
		LIMEN_PROPERTY( physics.ragdoll, "graph.physics.ragdoll", "skinned meshes are ragdolls" ).effects( RAGDOLL ),
		LIMEN_PROPERTY( followers, "graph.followers", "bones with a still body of their ragdoll solid that the animation moves" ),
	} );
	return table;
}

namespace {
	// older files name a spring chain's bone by a bare string: the node's name
	void upgradeRigging( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "graph" ) || !json["graph"].is_object() || !json["graph"].contains( "springChains" ) ) return;
		auto& chains = json["graph"]["springChains"];
		if ( chains.is_array() ) for ( auto& chain : chains ) {
			if ( !chain.is_object() || !chain.contains( "bones" ) || !chain["bones"].is_array() ) continue;
			for ( auto& bone : chain["bones"] ) if ( bone.is_string() ) { const auto name = bone.get<limen::stl::string>(); bone = ext::json::Value::object(); bone["node"] = name; }
		}
	}
	// bound to the root's Animator: a change rebuilds the rig, plays the animation at the new speed, or toggles the ragdoll; recorded, so a save keeps a ragdoll
	static limen::init::Registration riggingProperties( []{
		limen::property::Binding binding{ &limen::Animator::Rigging::properties(), []( limen::Entity& entity ) -> void* {
			auto* animator = limen::graph::instanceOf( entity ) ? limen::animator::of( entity ) : nullptr;
			return animator ? (void*) &animator->rigging : nullptr;
		}, []( limen::Entity& entity, const limen::property::Property& property ) {
			auto* animator = limen::graph::instanceOf( entity ) ? limen::animator::of( entity ) : nullptr;
			if ( animator && ( property.changes & limen::Animator::Rigging::ANIMATE ) ) {
				const auto animations = animator->rigging.animations;
				if ( limen::graph::skinned( entity ) && !animations.animation.empty() ) {
					limen::animator::animate( entity, animations.animation, animations.speed );
					animator->speed = animations.speed;
				}
			} else if ( animator && ( property.changes & limen::Animator::Rigging::RAGDOLL ) ) {
				limen::animator::ragdoll( entity, animator->rigging.physics.ragdoll );
			} else if ( animator ) animator->rig.stale = true;
			entity.wake();
		}, ::upgradeRigging };
		limen::property::bind( binding );
	} );

	pod::Matrix4f localOf( const pod::Transform<>& transform ) {
		return limen::matrix::translate( limen::matrix::identity(), transform.position ) * limen::quaternion::matrix( transform.orientation ) * limen::matrix::scale( limen::matrix::identity(), transform.scale );
	}
	// -1 for none, itself, or a parent it is not placed under: an importer may place a node in world space, as limen::graph::placeOf does
	int32_t parentOf( const limen::graph::Model& model, int32_t node ) {
		const auto& nodes = model.nodes;
		const int32_t parent = nodes[node].parent;
		const auto& described = nodes[node].description;
		const bool under = described ? ( described->transformSet & limen::description::Description::REFERENCE ) != 0 : true;
		return under && parent != node && 0 <= parent && parent < (int32_t) nodes.size() ? parent : -1;
	}
}

limen::Animator* limen::animator::of( limen::Object& root ) {
	return root.hasComponent<limen::Animator>() ? &root.getComponent<limen::Animator>() : nullptr;
}

void limen::animator::list( limen::Object& root ) {
	auto& roots = limen::graph::ofHolder<limen::Animators>( root ).roots;
	if ( std::find( roots.begin(), roots.end(), &root ) == roots.end() ) roots.emplace_back( &root );
}
void limen::animator::unlist( limen::Object& root ) {
	auto& holder = limen::graph::holderOf( root );
	if ( !holder.hasComponent<limen::Animators>() ) return;
	for ( auto& listed : holder.getComponent<limen::Animators>().roots ) if ( listed == &root ) listed = NULL;
}
void limen::animator::tick( limen::Component& holder, float delta ) {
	if ( !holder.hasComponent<limen::Animators>() ) return;
	auto& roots = holder.getComponent<limen::Animators>().roots;
	std::erase( roots, nullptr ); // unlisted
	for ( size_t i = 0; i < roots.size(); ++i ) {
		auto* root = roots[i];
		if ( !root || root->frozen() ) continue;
		limen::animator::update( *root, delta );
	}
}

limen::Animator* limen::animator::build( limen::Object& root ) {
	auto& animator = root.getComponent<limen::Animator>();
	animator = {};
	limen::description::load( limen::graph::layersOf( root ), limen::Animator::Rigging::properties(), &animator.rigging );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	const auto& model = limen::graph::modelOf( root );
	const int32_t count = (int32_t) model.nodes.size();
	animator.jointOf.assign( count, -1 );
	const auto add = [&]( int32_t node ) { limen::animator::add( model, animator, node ); };
	for ( int32_t i = 0; i < count; ++i ) if ( model.nodes[i].skin >= 0 && limen::animator::add( model, animator, i ) ) animator.skinned.emplace_back( limen::Animator::Skinned{ animator.jointOf[i], model.nodes[i].skin } );
	for ( const auto& name : model.skins ) if ( const auto found = resources.skins.map.find( name ); found != resources.skins.map.end() ) for ( const auto joint : found->second.joints ) add( joint );
	for ( const auto& name : model.animations ) if ( const auto found = resources.animations.map.find( name ); found != resources.animations.map.end() ) for ( const auto& channel : found->second.channels ) add( channel.node );
	// importer players start at their own time: Dark creatures' phases
	for ( const auto& imported : model.players ) {
		auto& player = animator.players.emplace_back();
		player.name = imported.name; player.skin = imported.skin; player.speed = imported.speed; player.time = imported.time; player.loop = imported.loop;
	}
	return &animator;
}

limen::Animator::Joint* limen::animator::add( const limen::graph::Model& model, Animator& animator, int32_t node ) {
	const int32_t count = (int32_t) model.nodes.size();
	if ( node < 0 || node >= count ) return nullptr;
	if ( animator.jointOf.size() < (size_t) count ) animator.jointOf.resize( count, -1 );
	// it and its ancestors, parents first
	limen::stl::vector<int32_t> chain;
	for ( int32_t at = node; 0 <= at && at < count && animator.jointOf[at] < 0 && chain.size() <= (size_t) count; at = ::parentOf( model, at ) ) chain.emplace_back( at );
	for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) {
		if ( animator.jointOf[*it] >= 0 ) continue; // a cycle
		const int32_t parent = ::parentOf( model, *it );
		animator.jointOf[*it] = (int32_t) animator.joints.size();
		auto& joint = animator.joints.emplace_back();
		joint.node = *it;
		joint.parent = parent >= 0 ? animator.jointOf[parent] : -1; // added before it
		joint.name = limen::graph::nameOf( model, *it );
		joint.pose = joint.rest = limen::graph::localOf( model, *it );
	}
	return limen::animator::jointOf( &animator, node );
}

limen::Animator::Joint* limen::animator::jointOf( Animator* animator, int32_t node ) {
	if ( !animator || node < 0 || node >= (int32_t) animator->jointOf.size() || animator->jointOf[node] < 0 ) return nullptr;
	return &animator->joints[animator->jointOf[node]];
}

pod::Transform<>& limen::animator::pose( Animator* animator, int32_t node ) {
	if ( auto* joint = limen::animator::jointOf( animator, node ) ) return joint->pose;
#if LIMEN_ENV_DREAMCAST
	static pod::Transform<> scratch;
#else
	static thread_local pod::Transform<> scratch;
#endif
	scratch = {};
	return scratch;
}

pod::Matrix4f limen::animator::world( Animator* animator, int32_t node ) {
	if ( !limen::animator::jointOf( animator, node ) ) return limen::matrix::identity();
	auto& joints = animator->joints;
	// up to the nearest joint computed this pass or the top, then down, caching each
#if LIMEN_ENV_DREAMCAST
	static limen::stl::vector<int32_t> chain;
#else
	static thread_local limen::stl::vector<int32_t> chain;
#endif
	chain.clear();
	int32_t at = animator->jointOf[node];
	for ( ; at >= 0 && joints[at].worldPass != animator->pass; at = joints[at].parent ) chain.emplace_back( at );
	pod::Matrix4f matrix = at >= 0 ? joints[at].world : limen::matrix::identity();
	for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) {
		auto& joint = joints[*it];
		matrix = matrix * ::localOf( joint.pose );
		joint.world = matrix; joint.worldPass = animator->pass;
	}
	return matrix;
}

void limen::animator::next( Animator& animator ) {
	if ( ++animator.pass == 0 ) {
		for ( auto& joint : animator.joints ) joint.worldPass = 0;
		animator.pass = 1;
	}
}
