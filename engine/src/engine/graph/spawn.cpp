// a graph node taken out of the scene and put back, see uf/engine/graph/spawn.h

#include <uf/engine/graph/spawn.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/object/freeze.h>
#include <uf/engine/object/behavior.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/io/io.h>

#include <algorithm>
#include <mutex>
#include <unordered_set>

#include "graph_internal.h"

namespace {
	void subtree( const uf::graph::Model& model, int32_t index, uf::stl::vector<int32_t>& out ) {
		const auto& nodes = model.nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return;
		out.push_back( index );
		for ( int32_t child : nodes[index].children ) if ( child != index ) subtree( model, child, out );
	}
	bool flagged( const uf::Object& root, int32_t index ) {
		const auto* instance = uf::graph::instanceOf( root );
		return instance && !instance->despawned.empty() && instance->despawned.count( uf::graph::keyOf( *instance->model, index ) ) > 0;
	}

	// rebuilds a ragdoll's bodies at its joints per `graph.physics.ragdoll`; respawned or restored joints have none
	void reragdoll( uf::Object& root ) {
		auto* animator = uf::animator::of( root );
		if ( !animator || !( animator->ragdolled || animator->rigging.physics.ragdoll ) ) return;
		uf::animator::ragdoll( root, false );
		uf::animator::ragdoll( root, animator->rigging.physics.ragdoll );
	}

	// an entity detached from the scene: its object, slices, bodies, volumes, animator listing and names released, nothing freed; messages to it
	// queue, hooks said to everyone are not heard; its spatial sounds pause until its emitter is near enough
	void leave( uf::Object& entity ) {
		entity.mute();
		uf::Object* root = NULL;
		if ( const auto* node = uf::graph::nodeOf( entity, &root ); node && root ) if ( auto* instance = uf::graph::instanceOf( *root ) ) graphdetail::releaseNode( *instance, *node, false );
		if ( uf::graph::instanceOf( std::as_const( entity ) ) ) uf::animator::unlist( entity );
		if ( entity.hasComponent<pod::PhysicsBody>() ) {
			// out of the world, only its motion kept: what it rested on or was joined to may go meanwhile; rebuilt as it is put back
			auto& body = entity.getComponent<pod::PhysicsBody>();
			uf::physics::destroy( entity );
			const auto velocity = body.velocity, spin = body.angularVelocity;
			const bool awake = body.activity.awake;
			body = pod::PhysicsBody{};
			body.velocity = velocity; body.angularVelocity = spin; body.activity.awake = awake;
		}
		uf::physics::removeMedia( entity );
		uf::io::away( entity );
		if ( entity.hasComponent<uf::AudioEmitter>() ) for ( auto& [ name, sources ] : entity.getComponent<uf::AudioEmitter>().get() ) for ( auto& source : sources ) {
			if ( source.settings.spatial && source.alSource.playing() ) uf::audio::pause( source );
		}
	}
	// ...restored as it is put back, its object first since a mesh body uses what it draws; animated ones go to `animated` to be ragdolled again
	void rejoin( uf::Object& entity, uf::stl::vector<uf::Object*>& animated ) {
		uf::Object* root = NULL;
		const auto* node = uf::graph::nodeOf( entity, &root );
		const bool meshed = node && root && 0 <= node->mesh && node->mesh < (int32_t) uf::graph::modelOf( *root ).meshes.size();
		if ( meshed ) {
			std::lock_guard<std::mutex> lock( *uf::graph::ofHolder<uf::graph::Resources>( *root ).mutex );
			graphdetail::addObject( *root, *node, entity );
		}
		const auto& physics = uf::ObjectBehavior::physicsOf( entity );
		const auto* awayBody = std::as_const( entity ).getComponentPointer<pod::PhysicsBody>();
		const bool moved = awayBody != NULL;
		const pod::Vector3f velocity = moved ? awayBody->velocity : pod::Vector3f{}, spin = moved ? awayBody->angularVelocity : pod::Vector3f{};
		const bool awake = !moved || awayBody->activity.awake;
		if ( physics.type != uf::ObjectBehavior::NONE ) uf::ObjectBehavior::rebody( entity );
		if ( meshed && !physics.ofItsMesh() ) uf::graph::reload( *root, *node ); // drawn; a mesh body's was drawn by rebody
		// its body resumes its motion and freeze; one its physics no longer builds is removed, a ragdoll's is rebuilt with it
		auto* body = entity.hasComponent<pod::PhysicsBody>() ? &entity.getComponent<pod::PhysicsBody>() : NULL;
		if ( body && !body->world ) entity.deleteComponent<pod::PhysicsBody>();
		else if ( body ) {
			if ( moved && body->inverseMass > 0.0f ) {
				uf::physics::setVelocity( *body, velocity );
				uf::physics::setAngularVelocity( *body, spin );
				if ( !awake ) body->activity.awake = false;
			}
			if ( entity.frozen() ) uf::physics::freeze( *body, true );
		}
		uf::ObjectBehavior::media( entity );
		if ( uf::animator::of( entity ) ) { uf::animator::list( entity ); animated.emplace_back( &entity ); }
		uf::io::attach( entity );
		entity.mute( false ); // a notification it missed, a renderer made again, it hears now
		entity.wake();
	}

	// detaches the topmost of what goes, with its descendants; its parent transform's address is kept to restore under
	void detach( uf::Object& top ) {
		if ( top.hasParent() ) {
			if ( top.hasComponent<uf::graph::Part>() ) top.getComponent<uf::graph::Part>().under = std::as_const( top.getParent() ).getComponentPointer<pod::Transform<>>();
			top.getParent().removeChild( top );
		}
		top.process( []( uf::Entity* each ) { ::leave( each->as<uf::Object>() ); } );
	}
	// ...put back under `parent`, which replaces the old parent transform, rebuilt or gone since; `back` collects what came with it
	void attach( uf::Object& top, uf::Object& parent, uf::stl::unordered_set<const uf::Entity*>& back, uf::stl::vector<uf::Object*>& animated ) {
		parent.addChild( top );
		if ( top.hasComponent<uf::graph::Part>() ) {
			auto& part = top.getComponent<uf::graph::Part>();
			if ( part.under && top.hasComponent<pod::Transform<>>() ) {
				auto& transform = top.getComponent<pod::Transform<>>();
				if ( transform.reference == part.under ) transform.reference = &parent.getComponent<pod::Transform<>>();
			}
			part.under = NULL;
		}
		top.process( [&]( uf::Entity* each ) { back.insert( each ); ::rejoin( each->as<uf::Object>(), animated ); } );
	}
}

uf::graph::Instance* uf::graph::instanceOf( uf::Object& root ) {
	return root.hasComponent<uf::graph::Instance>() ? &root.getComponent<uf::graph::Instance>() : nullptr;
}
const uf::graph::Instance* uf::graph::instanceOf( const uf::Object& root ) { // never creates it
	return root.getComponentPointer<uf::graph::Instance>();
}
const uf::graph::Model& uf::graph::modelOf( const uf::Object& root ) {
	static const uf::graph::Model none;
	const auto* instance = uf::graph::instanceOf( root );
	return instance && instance->model ? *instance->model : none;
}
uf::Object* uf::graph::entityOf( const uf::Object& root, int32_t node ) {
	const auto* instance = uf::graph::instanceOf( root );
	return instance ? instance->entityOf( node ) : NULL;
}
void uf::graph::setEntity( uf::Object& root, int32_t node, uf::Object* entity ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( node < 0 || !instance || ( !entity && !instance->entityOf( node ) ) ) return;
	auto& entities = instance->entities;
	if ( (size_t) node >= entities.size() ) entities.resize( std::max( instance->model->nodes.size(), (size_t) node + 1 ), NULL );
	entities[node] = entity;
	if ( entity && entity != &root ) entity->getComponent<uf::graph::Part>() = { &root, node };
}
const pod::Node* uf::graph::find( const uf::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	return 0 <= index && index < nodes.size() ? &nodes[index] : NULL;
}
const pod::Node* uf::graph::find( const uf::graph::Model& model, const uf::stl::string& name ) {
	const auto& nodes = model.nodes;
	for ( size_t i = 0; i < nodes.size(); ++i ) if ( uf::graph::nameOf( model, (int32_t) i ) == name ) return &nodes[i];
	return NULL;
}
const pod::Node* uf::graph::nodeOf( uf::Object& entity, uf::Object** out ) {
	const auto* part = std::as_const( entity ).getComponentPointer<uf::graph::Part>();
	if ( !part || !part->root ) return NULL;
	auto& root = *part->root;
	const int32_t index = uf::graph::nodeIn( root, entity );
	if ( index < 0 ) return NULL;
	if ( out ) *out = &root;
	return &uf::graph::modelOf( root ).nodes[index];
}
size_t uf::graph::spawnUnmade( uf::Object& root, int32_t index ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( !instance || !instance->model || index < 0 || index >= (int32_t) instance->model->nodes.size() || instance->entityOf( index ) ) return 0;
	instance->despawned.insert( uf::graph::keyOf( *instance->model, index ) ); // spawn() puts back what is flagged out
	return uf::graph::spawn( root, index );
}
int32_t uf::graph::nodeIn( const uf::Object& root, const uf::Object& entity ) {
	const auto* part = entity.getComponentPointer<uf::graph::Part>();
	const auto* instance = uf::graph::instanceOf( root );
	return instance && part && part->root == &root && part->node < (int32_t) instance->model->nodes.size() && instance->entityOf( part->node ) == &entity ? part->node : -1;
}
bool uf::graph::despawned( const uf::Object& root, int32_t index ) {
	return flagged( root, index );
}
bool uf::graph::gone( const uf::Object& root, int32_t index ) {
	const auto* instance = uf::graph::instanceOf( root );
	return instance && !instance->gone.empty() && instance->gone.count( uf::graph::keyOf( *instance->model, index ) ) > 0;
}

size_t uf::graph::despawn( uf::Object& root, int32_t index, uf::stl::vector<uf::Object*>* detached ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( !instance ) return 0; // no entities to take out
	if ( instance->hold.released || !instance->hold.home ) return 0;
	if ( detached && flagged( root, index ) ) return 0; // already detached, alone or with an ancestor
	const auto& model = *instance->model;
	uf::stl::vector<int32_t> nodes;
	subtree( model, index, nodes );
	size_t had = 0;
	for ( int32_t node : nodes ) {
		had += instance->entityOf( node ) != NULL;
		graphdetail::releaseNode( *instance, model.nodes[node], false );
	}
	{
		std::unordered_set<uf::Entity*> owned;
		for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) owned.insert( entity );
		auto& scene = uf::scene::getCurrentScene();
		uf::Entity* controller = scene.getPlayer().getUid() != scene.getUid() ? &scene.getPlayer() : NULL;
		uf::stl::vector<uf::Entity*> survivors;
		for ( int32_t node : nodes ) {
			auto* top = instance->entityOf( node );
			if ( !top ) continue;
			top->process( [&]( uf::Entity* entity ) {
				if ( entity == top || owned.count( entity ) ) return;
				if ( entity == controller || uf::object::persists( entity->as<uf::Object>() ) ) survivors.push_back( entity );
			});
		}
		for ( auto* survivor : survivors ) {
			bool below = false;
			for ( auto* above = survivor->hasParent() ? &survivor->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) below = std::find( survivors.begin(), survivors.end(), above ) != survivors.end();
			if ( below || !survivor->hasComponent<pod::Transform<>>() || !root.hasComponent<pod::Transform<>>() ) continue;
			const auto world = uf::transform::model( survivor->getComponent<pod::Transform<>>(), true );
			root.moveChild( *survivor );
			auto& rootTransform = root.getComponent<pod::Transform<>>();
			auto& transform = survivor->getComponent<pod::Transform<>>();
			transform = uf::transform::fromMatrix( uf::matrix::inverse( uf::transform::model( rootTransform, true ) ) * world );
			transform.reference = &rootTransform;
			instance->survivors.emplace_back( survivor->getUid() );
		}
	}

	// uf::io queues messages to them while away; flagged despawned before they go, or their going reads as the game removing them
	for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) uf::io::away( *entity );
	for ( int32_t node : nodes ) instance->despawned.insert( uf::graph::keyOf( model, node ) );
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
	if ( !detached ) for ( int32_t node : nodes ) uf::graph::setEntity( root, node, NULL );
	else {
		uf::scene::invalidateGraphs();
		uf::renderer::states::rebuild = true; // a frame may have recorded draws of its objects
	}
	return had;
}

size_t uf::graph::spawn( uf::Object& root, int32_t index ) {
	auto* out = uf::graph::instanceOf( root );
	if ( !out || out->hold.released || !out->hold.home || !flagged( root, index ) ) return 0;
	// the topmost despawned node is put back under its parent's entity, with what is below it
	const auto& above = out->model->nodes;
	while ( above[index].parent >= 0 && above[index].parent != index && flagged( root, above[index].parent ) ) index = above[index].parent;

	auto& holder = uf::graph::holderOf( root );
	auto& drawn = holder.getComponent<uf::graph::Drawn>();
	uf::stl::vector<int32_t> nodes;
	subtree( *out->model, index, nodes );
	// each node's entity, top first: a detached one goes back under its parent's with its descendants, a missing one is made again;
	// one whose parent is missing stays out, a detached one deleted
	uf::stl::vector<uf::Object*> created, animated;
	uf::stl::unordered_set<const uf::Entity*> back;
	for ( int32_t each : nodes ) {
		const int32_t up = above[each].parent;
		uf::Object* parent = 0 <= up && up < (int32_t) above.size() && up != each ? uf::graph::entityOf( root, up ) : NULL;
		if ( each == index && !parent ) parent = &root;
		auto* entity = uf::graph::entityOf( root, each );
		if ( entity && ( entity == &root || entity->hasParent() ) ) continue; // already in the scene with its ancestor
		if ( !parent ) { if ( entity ) entity->queueDeletion(); continue; }
		if ( entity ) { ::attach( *entity, *parent, back, animated ); continue; }
		// not under the registry lock: making entities reads none of it, and a node's file children start here
		uf::graph::makeSubtree( root, each, *parent );
		if ( auto* top = uf::graph::entityOf( root, each ) ) created.emplace_back( top );
	}
	for ( auto* top : created ) top->process( []( uf::Entity* entity ) { if ( !entity->isValid() ) entity->initialize(); } );
	if ( !created.empty() ) uf::animator::anchorAll( root ); // made again under a bone it is anchored to
	// respawned or restored ragdoll joints have no bodies
	for ( auto* each : animated ) ::reragdoll( *each );
	if ( auto* animator = uf::animator::of( root ); animator && std::any_of( nodes.begin(), nodes.end(), [&]( int32_t each ) { return uf::animator::jointOf( animator, each ) != nullptr; } ) ) ::reragdoll( root );
	auto& instance = *uf::graph::instanceOf( root ); // present: a node of it was out
	const auto& model = *instance.model;
	size_t count = 0;
	for ( int32_t each : nodes ) {
		const auto& n = model.nodes[each];
		instance.despawned.erase( uf::graph::keyOf( model, each ) );
		auto* entity = instance.entityOf( each );
		if ( !entity ) continue;
		++count;
		if ( back.count( entity ) ) continue; // drawn as it was put back
		if ( 0 <= n.mesh && n.mesh < (int32_t) model.meshes.size() ) {
			uf::graph::touch( drawn, model.meshes[n.mesh] );
			uf::graph::reload( root, n );
		}
	}
	drawn.stale = true;
	uf::renderer::states::rebuild = true;
	uf::scene::getCurrentScene().invalidateGraph();
	return count;
}
