// a graph node taken out of the scene and put back, see limen/engine/graph/spawn.h

#include <limen/engine/graph/spawn.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/object/freeze.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/io/io.h>

#include <algorithm>
#include <mutex>
#include <unordered_set>

#include "graph_internal.h"

namespace {
	void subtree( const limen::graph::Model& model, int32_t index, limen::stl::vector<int32_t>& out ) {
		const auto& nodes = model.nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return;
		out.push_back( index );
		for ( int32_t child : nodes[index].children ) if ( child != index ) subtree( model, child, out );
	}
	bool flagged( const limen::Object& root, int32_t index ) {
		const auto* instance = limen::graph::instanceOf( root );
		return instance && !instance->despawned.empty() && instance->despawned.count( limen::graph::keyOf( *instance->model, index ) ) > 0;
	}

	// rebuilds a ragdoll's bodies at its joints per `graph.physics.ragdoll`; respawned or restored joints have none
	void reragdoll( limen::Object& root ) {
		auto* animator = limen::animator::of( root );
		if ( !animator || !( animator->ragdolled || animator->rigging.physics.ragdoll ) ) return;
		limen::animator::ragdoll( root, false );
		limen::animator::ragdoll( root, animator->rigging.physics.ragdoll );
	}

	// an entity detached from the scene: its object, slices, bodies, volumes, animator listing and names released, nothing freed; messages to it
	// queue, hooks said to everyone are not heard; its spatial sounds pause until its emitter is near enough
	void leave( limen::Object& entity ) {
		entity.mute();
		limen::Object* root = NULL;
		if ( const auto* node = limen::graph::nodeOf( entity, &root ); node && root ) if ( auto* instance = limen::graph::instanceOf( *root ) ) graphdetail::releaseNode( *instance, *node, false );
		if ( limen::graph::instanceOf( std::as_const( entity ) ) ) limen::animator::unlist( entity );
		if ( entity.hasComponent<pod::PhysicsBody>() ) {
			// out of the world, only its motion kept: what it rested on or was joined to may go meanwhile; rebuilt as it is put back
			auto& body = entity.getComponent<pod::PhysicsBody>();
			limen::physics::destroy( entity );
			const auto velocity = body.velocity, spin = body.angularVelocity;
			const bool awake = body.activity.awake;
			body = pod::PhysicsBody{};
			body.velocity = velocity; body.angularVelocity = spin; body.activity.awake = awake;
		}
		limen::physics::removeMedia( entity );
		limen::io::away( entity );
		if ( entity.hasComponent<limen::AudioEmitter>() ) for ( auto& [ name, sources ] : entity.getComponent<limen::AudioEmitter>().get() ) for ( auto& source : sources ) {
			if ( source.settings.spatial && source.alSource.playing() ) limen::audio::pause( source );
		}
	}
	// ...restored as it is put back, its object first since a mesh body uses what it draws; animated ones go to `animated` to be ragdolled again
	void rejoin( limen::Object& entity, limen::stl::vector<limen::Object*>& animated ) {
		limen::Object* root = NULL;
		const auto* node = limen::graph::nodeOf( entity, &root );
		const bool meshed = node && root && 0 <= node->mesh && node->mesh < (int32_t) limen::graph::modelOf( *root ).meshes.size();
		if ( meshed ) {
			std::lock_guard<std::mutex> lock( *limen::graph::ofHolder<limen::graph::Resources>( *root ).mutex );
			graphdetail::addObject( *root, *node, entity );
		}
		const auto& physics = limen::ObjectBehavior::physicsOf( entity );
		const auto* awayBody = std::as_const( entity ).getComponentPointer<pod::PhysicsBody>();
		const bool moved = awayBody != NULL;
		const pod::Vector3f velocity = moved ? awayBody->velocity : pod::Vector3f{}, spin = moved ? awayBody->angularVelocity : pod::Vector3f{};
		const bool awake = !moved || awayBody->activity.awake;
		if ( physics.type != limen::ObjectBehavior::NONE ) limen::ObjectBehavior::rebody( entity );
		if ( meshed && !limen::ObjectBehavior::ofItsMesh( physics ) ) limen::graph::reload( *root, *node ); // drawn; a mesh body's was drawn by rebody
		// its body resumes its motion and freeze; one its physics no longer builds is removed, a ragdoll's is rebuilt with it
		auto* body = entity.hasComponent<pod::PhysicsBody>() ? &entity.getComponent<pod::PhysicsBody>() : NULL;
		if ( body && !body->world ) entity.deleteComponent<pod::PhysicsBody>();
		else if ( body ) {
			if ( moved && body->inverseMass > 0.0f ) {
				limen::physics::setVelocity( *body, velocity );
				limen::physics::setAngularVelocity( *body, spin );
				if ( !awake ) body->activity.awake = false;
			}
			if ( entity.frozen() ) limen::physics::freeze( *body, true );
		}
		limen::ObjectBehavior::media( entity );
		if ( limen::animator::of( entity ) ) { limen::animator::list( entity ); animated.emplace_back( &entity ); }
		limen::io::attach( entity );
		entity.mute( false ); // a notification it missed, a renderer made again, it hears now
		entity.wake();
	}

	// detaches the topmost of what goes, with its descendants; its parent transform's address is kept to restore under
	void detach( limen::Object& top ) {
		if ( top.hasParent() ) {
			if ( top.hasComponent<limen::graph::Part>() ) top.getComponent<limen::graph::Part>().under = std::as_const( top.getParent() ).getComponentPointer<pod::Transform<>>();
			top.getParent().removeChild( top );
		}
		top.process( []( limen::Entity* each ) { ::leave( each->as<limen::Object>() ); } );
	}
	// ...put back under `parent`, which replaces the old parent transform, rebuilt or gone since; `back` collects what came with it
	void attach( limen::Object& top, limen::Object& parent, limen::stl::unordered_set<const limen::Entity*>& back, limen::stl::vector<limen::Object*>& animated ) {
		parent.addChild( top );
		if ( top.hasComponent<limen::graph::Part>() ) {
			auto& part = top.getComponent<limen::graph::Part>();
			if ( part.under && top.hasComponent<pod::Transform<>>() ) {
				auto& transform = top.getComponent<pod::Transform<>>();
				if ( transform.reference == part.under ) transform.reference = &parent.getComponent<pod::Transform<>>();
			}
			part.under = NULL;
		}
		top.process( [&]( limen::Entity* each ) { back.insert( each ); ::rejoin( each->as<limen::Object>(), animated ); } );
	}
}

limen::graph::Instance* limen::graph::instanceOf( limen::Object& root ) {
	return root.hasComponent<limen::graph::Instance>() ? &root.getComponent<limen::graph::Instance>() : nullptr;
}
const limen::graph::Instance* limen::graph::instanceOf( const limen::Object& root ) { // never creates it
	return root.getComponentPointer<limen::graph::Instance>();
}
const limen::graph::Model& limen::graph::modelOf( const limen::Object& root ) {
	static const limen::graph::Model none;
	const auto* instance = limen::graph::instanceOf( root );
	return instance && instance->model ? *instance->model : none;
}
limen::Object* limen::graph::entityOf( const limen::Object& root, int32_t node ) {
	const auto* instance = limen::graph::instanceOf( root );
	return instance ? instance->entityOf( node ) : NULL;
}
void limen::graph::setEntity( limen::Object& root, int32_t node, limen::Object* entity ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( node < 0 || !instance || ( !entity && !instance->entityOf( node ) ) ) return;
	auto& entities = instance->entities;
	if ( (size_t) node >= entities.size() ) entities.resize( std::max( instance->model->nodes.size(), (size_t) node + 1 ), NULL );
	entities[node] = entity;
	if ( entity && entity != &root ) entity->getComponent<limen::graph::Part>() = { &root, node };
}
const pod::Node* limen::graph::find( const limen::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	return 0 <= index && index < nodes.size() ? &nodes[index] : NULL;
}
const pod::Node* limen::graph::find( const limen::graph::Model& model, const limen::stl::string& name ) {
	const auto& nodes = model.nodes;
	for ( size_t i = 0; i < nodes.size(); ++i ) if ( limen::graph::nameOf( model, (int32_t) i ) == name ) return &nodes[i];
	return NULL;
}
const pod::Node* limen::graph::nodeOf( limen::Object& entity, limen::Object** out ) {
	const auto* part = std::as_const( entity ).getComponentPointer<limen::graph::Part>();
	if ( !part || !part->root ) return NULL;
	auto& root = *part->root;
	const int32_t index = limen::graph::nodeIn( root, entity );
	if ( index < 0 ) return NULL;
	if ( out ) *out = &root;
	return &limen::graph::modelOf( root ).nodes[index];
}
size_t limen::graph::spawnUnmade( limen::Object& root, int32_t index ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance || !instance->model || index < 0 || index >= (int32_t) instance->model->nodes.size() || instance->entityOf( index ) ) return 0;
	instance->despawned.insert( limen::graph::keyOf( *instance->model, index ) ); // spawn() puts back what is flagged out
	return limen::graph::spawn( root, index );
}
int32_t limen::graph::nodeIn( const limen::Object& root, const limen::Object& entity ) {
	const auto* part = entity.getComponentPointer<limen::graph::Part>();
	const auto* instance = limen::graph::instanceOf( root );
	return instance && part && part->root == &root && part->node < (int32_t) instance->model->nodes.size() && instance->entityOf( part->node ) == &entity ? part->node : -1;
}
bool limen::graph::despawned( const limen::Object& root, int32_t index ) {
	return flagged( root, index );
}
bool limen::graph::gone( const limen::Object& root, int32_t index ) {
	const auto* instance = limen::graph::instanceOf( root );
	return instance && !instance->gone.empty() && instance->gone.count( limen::graph::keyOf( *instance->model, index ) ) > 0;
}

size_t limen::graph::despawn( limen::Object& root, int32_t index, limen::stl::vector<limen::Object*>* detached ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance ) return 0; // no entities to take out
	if ( instance->hold.released || !instance->hold.home ) return 0;
	if ( detached && flagged( root, index ) ) return 0; // already detached, alone or with an ancestor
	const auto& model = *instance->model;
	limen::stl::vector<int32_t> nodes;
	subtree( model, index, nodes );
	size_t had = 0;
	for ( int32_t node : nodes ) {
		had += instance->entityOf( node ) != NULL;
		graphdetail::releaseNode( *instance, model.nodes[node], false );
	}
	{
		std::unordered_set<limen::Entity*> owned;
		for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) owned.insert( entity );
		auto& scene = limen::scene::current();
		limen::Entity* controller = scene.getPlayer().uid() != scene.uid() ? &scene.getPlayer() : NULL;
		limen::stl::vector<limen::Entity*> survivors;
		for ( int32_t node : nodes ) {
			auto* top = instance->entityOf( node );
			if ( !top ) continue;
			top->process( [&]( limen::Entity* entity ) {
				if ( entity == top || owned.count( entity ) ) return;
				if ( entity == controller || limen::object::persists( entity->as<limen::Object>() ) ) survivors.push_back( entity );
			});
		}
		for ( auto* survivor : survivors ) {
			bool below = false;
			for ( auto* above = survivor->hasParent() ? &survivor->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) below = std::find( survivors.begin(), survivors.end(), above ) != survivors.end();
			if ( below || !survivor->hasComponent<pod::Transform<>>() || !root.hasComponent<pod::Transform<>>() ) continue;
			const auto world = limen::transform::model( survivor->getComponent<pod::Transform<>>(), true );
			root.moveChild( *survivor );
			auto& rootTransform = root.getComponent<pod::Transform<>>();
			auto& transform = survivor->getComponent<pod::Transform<>>();
			transform = limen::transform::fromMatrix( limen::matrix::inverse( limen::transform::model( rootTransform, true ) ) * world );
			transform.reference = &rootTransform;
			instance->survivors.emplace_back( survivor->uid() );
		}
	}

	// limen::io queues messages to them while away; flagged despawned before they go, or their going reads as the game removing them
	for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) limen::io::away( *entity );
	for ( int32_t node : nodes ) instance->despawned.insert( limen::graph::keyOf( model, node ) );
	// top entities only, their descendants go with them: destroyed, or detached and still their nodes'
	for ( int32_t node : nodes ) {
		auto* entity = instance->entityOf( node );
		if ( !entity ) continue;
		bool below = false;
		for ( auto* above = entity->hasParent() ? &entity->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) {
			for ( int32_t other : nodes ) if ( other != node && instance->entityOf( other ) == above ) { below = true; break; }
		}
		if ( below ) continue;
		if ( !detached ) { entity->queueDeletion(); continue; }
		::detach( *entity );
		detached->emplace_back( entity );
	}
	if ( !detached ) for ( int32_t node : nodes ) limen::graph::setEntity( root, node, NULL );
	else {
		limen::scene::invalidateGraphs();
		limen::renderer::states::rebuild = true; // a frame may have recorded draws of its objects
	}
	return had;
}

size_t limen::graph::spawn( limen::Object& root, int32_t index ) {
	auto* out = limen::graph::instanceOf( root );
	if ( !out || out->hold.released || !out->hold.home || !flagged( root, index ) ) return 0;
	// the topmost despawned node is put back under its parent's entity, with what is below it
	const auto& above = out->model->nodes;
	while ( above[index].parent >= 0 && above[index].parent != index && flagged( root, above[index].parent ) ) index = above[index].parent;

	auto& holder = limen::graph::holderOf( root );
	auto& drawn = holder.getComponent<limen::graph::Drawn>();
	limen::stl::vector<int32_t> nodes;
	subtree( *out->model, index, nodes );
	// each node's entity, top first: a detached one goes back under its parent's with its descendants, a missing one is made again;
	// one whose parent is missing stays out, a detached one deleted
	limen::stl::vector<limen::Object*> created, animated;
	limen::stl::unordered_set<const limen::Entity*> back;
	for ( int32_t each : nodes ) {
		const int32_t up = above[each].parent;
		limen::Object* parent = 0 <= up && up < (int32_t) above.size() && up != each ? limen::graph::entityOf( root, up ) : NULL;
		if ( each == index && !parent ) parent = &root;
		auto* entity = limen::graph::entityOf( root, each );
		if ( entity && ( entity == &root || entity->hasParent() ) ) continue; // already in the scene with its ancestor
		if ( !parent ) { if ( entity ) entity->queueDeletion(); continue; }
		if ( entity ) { ::attach( *entity, *parent, back, animated ); continue; }
		// not under the registry lock: making entities reads none of it, and a node's file children start here
		limen::graph::makeSubtree( root, each, *parent );
		if ( auto* top = limen::graph::entityOf( root, each ) ) created.emplace_back( top );
	}
	for ( auto* top : created ) top->process( []( limen::Entity* entity ) { if ( !entity->isValid() ) entity->initialize(); } );
	if ( !created.empty() ) limen::animator::anchorAll( root ); // made again under a bone it is anchored to
	// respawned or restored ragdoll joints have no bodies
	for ( auto* each : animated ) ::reragdoll( *each );
	if ( auto* animator = limen::animator::of( root ); animator && std::any_of( nodes.begin(), nodes.end(), [&]( int32_t each ) { return limen::animator::jointOf( animator, each ) != nullptr; } ) ) ::reragdoll( root );
	auto& instance = *limen::graph::instanceOf( root ); // present: a node of it was out
	const auto& model = *instance.model;
	size_t count = 0;
	for ( int32_t each : nodes ) {
		const auto& n = model.nodes[each];
		instance.despawned.erase( limen::graph::keyOf( model, each ) );
		auto* entity = instance.entityOf( each );
		if ( !entity ) continue;
		++count;
		if ( back.count( entity ) ) continue; // drawn as it was put back
		if ( 0 <= n.mesh && n.mesh < (int32_t) model.meshes.size() ) {
			limen::graph::touch( drawn, model.meshes[n.mesh] );
			limen::graph::reload( root, n );
		}
	}
	drawn.stale = true;
	limen::renderer::states::rebuild = true;
	limen::scene::current().invalidateGraph();
	return count;
}
