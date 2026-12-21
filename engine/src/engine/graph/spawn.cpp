// A node of a graph taken out of the scene and put back (see uf/engine/graph/spawn.h)

#include <uf/engine/graph/spawn.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/object/freeze.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/matrix.h>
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
}

uf::graph::Instance* uf::graph::instanceOf( uf::Object& root ) {
	return root.hasComponent<uf::graph::Instance>() ? &root.getComponent<uf::graph::Instance>() : nullptr;
}
const uf::graph::Instance* uf::graph::instanceOf( const uf::Object& root ) { // (made by none of its readers)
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
bool uf::graph::despawned( const uf::Object& root, int32_t index ) {
	return flagged( root, index );
}
bool uf::graph::gone( const uf::Object& root, int32_t index ) {
	const auto* instance = uf::graph::instanceOf( root );
	return instance && !instance->gone.empty() && instance->gone.count( uf::graph::keyOf( *instance->model, index ) ) > 0;
}

size_t uf::graph::despawn( uf::Object& root, int32_t index ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( !instance ) return 0; // (no entities to take out)
	if ( instance->hold.released || !instance->hold.home ) return 0;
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

	// what is sent to them while they are away is kept for them (uf::io); despawned before they go (what goes otherwise the game took out)
	for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) uf::io::away( *entity );
	for ( int32_t node : nodes ) instance->despawned.insert( uf::graph::keyOf( model, node ) );
	// the entities that are not below another that goes (the ones below go with it)
	for ( int32_t node : nodes ) {
		auto* entity = instance->entityOf( node );
		if ( !entity ) continue;
		bool below = false;
		for ( auto* above = entity->hasParent() ? &entity->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) {
			for ( int32_t other : nodes ) if ( other != node && instance->entityOf( other ) == above ) { below = true; break; }
		}
		if ( !below ) entity->queueDeletion();
	}
	for ( int32_t node : nodes ) uf::graph::setEntity( root, node, NULL );
	return had;
}

size_t uf::graph::spawn( uf::Object& root, int32_t index ) {
	auto* out = uf::graph::instanceOf( root );
	if ( !out || out->hold.released || !out->hold.home || !flagged( root, index ) ) return 0;
	// topmost despawned node is made a child of its parent's entity, with what is below it
	const auto& above = out->model->nodes;
	while ( above[index].parent >= 0 && above[index].parent != index && flagged( root, above[index].parent ) ) index = above[index].parent;
	const auto& node = above[index];
	uf::Object* parent = NULL;
	if ( node.parent >= 0 && node.parent < (int32_t) above.size() && node.parent != index ) parent = uf::graph::entityOf( root, node.parent );
	if ( !parent ) parent = &root;

	auto& holder = uf::graph::holderOf( root );
	auto& drawn = holder.getComponent<uf::graph::Drawn>();
	uf::stl::vector<int32_t> nodes;
	subtree( *out->model, index, nodes );
	{
		std::lock_guard<std::mutex> lock( *holder.getComponent<uf::graph::Resources>().mutex );
		uf::graph::process( root, index, *parent );
	}
	size_t made = 0;
	if ( auto* top = uf::graph::entityOf( root, index ) ) {
		top->process( []( uf::Entity* entity ) { if ( !entity->isValid() ) entity->initialize(); } );
	}
	// a ragdoll's joints made again have no bodies: its bodies made again, of where its joints are, as its `graph.physics.ragdoll` says now
	if ( auto* animator = uf::animator::of( root ); animator && ( animator->ragdolled || animator->rigging.physics.ragdoll ) && std::any_of( nodes.begin(), nodes.end(), [&]( int32_t each ) { return uf::animator::jointOf( animator, each ) != nullptr; } ) ) {
		uf::graph::ragdoll( root, false );
		uf::graph::ragdoll( root, animator->rigging.physics.ragdoll );
	}
	auto& instance = *uf::graph::instanceOf( root ); // (one is out: it has one)
	const auto& model = *instance.model;
	for ( int32_t each : nodes ) {
		const auto& n = model.nodes[each];
		instance.despawned.erase( uf::graph::keyOf( model, each ) );
		if ( !instance.entityOf( each ) ) continue;
		++made;
		if ( 0 <= n.mesh && n.mesh < (int32_t) model.primitives.size() ) {
			uf::graph::touch( drawn, model.primitives[n.mesh] );
			uf::graph::reload( root, n );
		}
	}
	drawn.stale = true;
	uf::renderer::states::rebuild = true;
	uf::scene::getCurrentScene().invalidateGraph();
	return made;
}
