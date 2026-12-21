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
	void subtree( pod::Graph& graph, int32_t index, uf::stl::vector<int32_t>& out ) {
		const auto& nodes = graph.model->nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return;
		out.push_back( index );
		for ( int32_t child : nodes[index].children ) if ( child != index ) subtree( graph, child, out );
	}
	bool flagged( const pod::Graph& graph, int32_t index ) {
		const auto* instance = uf::graph::instanceOf( graph );
		return instance && !instance->despawned.empty() && instance->despawned.count( uf::graph::keyOf( graph, index ) ) > 0;
	}
}

uf::graph::Instance* uf::graph::instanceOf( pod::Graph& graph ) {
	return graph.rootEntity ? &graph.rootEntity->getComponent<uf::graph::Instance>() : nullptr;
}
const uf::graph::Instance* uf::graph::instanceOf( const pod::Graph& graph ) { // (made by none of its readers)
	return graph.rootEntity ? static_cast<const uf::Object*>( graph.rootEntity )->getComponentPointer<uf::graph::Instance>() : nullptr;
}
uf::Object* uf::graph::entityOf( const pod::Graph& graph, int32_t node ) {
	const auto* instance = uf::graph::instanceOf( graph );
	return instance ? instance->entityOf( node ) : NULL;
}
void uf::graph::setEntity( pod::Graph& graph, int32_t node, uf::Object* entity ) {
	if ( node < 0 || !graph.rootEntity || ( !entity && !uf::graph::entityOf( graph, node ) ) ) return;
	auto& entities = uf::graph::instanceOf( graph )->entities;
	if ( (size_t) node >= entities.size() ) entities.resize( std::max( graph.model->nodes.size(), (size_t) node + 1 ), NULL );
	entities[node] = entity;
	if ( entity && entity != graph.rootEntity ) entity->getComponent<uf::graph::Part>() = { graph.rootEntity, node };
}
bool uf::graph::despawned( const pod::Graph& graph, int32_t index ) {
	return flagged( graph, index );
}
bool uf::graph::gone( const pod::Graph& graph, int32_t index ) {
	const auto* instance = uf::graph::instanceOf( graph );
	return instance && !instance->gone.empty() && instance->gone.count( uf::graph::keyOf( graph, index ) ) > 0;
}

size_t uf::graph::despawn( pod::Graph& graph, int32_t index ) {
	if ( graph.released || !graph.home ) return 0;
	auto* instance = uf::graph::instanceOf( graph );
	if ( !instance ) return 0; // (no entities to take out)
	uf::stl::vector<int32_t> nodes;
	subtree( graph, index, nodes );
	size_t had = 0;
	for ( int32_t node : nodes ) {
		had += instance->entityOf( node ) != NULL;
		graphdetail::releaseNode( graph, graph.model->nodes[node], false );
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
		auto* root = graph.rootEntity;
		for ( auto* survivor : survivors ) {
			bool below = false;
			for ( auto* above = survivor->hasParent() ? &survivor->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) below = std::find( survivors.begin(), survivors.end(), above ) != survivors.end();
			if ( below || !root || !survivor->hasComponent<pod::Transform<>>() || !root->hasComponent<pod::Transform<>>() ) continue;
			const auto world = uf::transform::model( survivor->getComponent<pod::Transform<>>(), true );
			root->moveChild( *survivor );
			auto& rootTransform = root->getComponent<pod::Transform<>>();
			auto& transform = survivor->getComponent<pod::Transform<>>();
			transform = uf::transform::fromMatrix( uf::matrix::inverse( uf::transform::model( rootTransform, true ) ) * world );
			transform.reference = &rootTransform;
		}
	}

	// what is sent to them while they are away is kept for them (uf::io); despawned before they go (what goes otherwise the game took out)
	for ( int32_t node : nodes ) if ( auto* entity = instance->entityOf( node ) ) uf::io::away( *entity );
	for ( int32_t node : nodes ) instance->despawned.insert( uf::graph::keyOf( graph, node ) );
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
	for ( int32_t node : nodes ) uf::graph::setEntity( graph, node, NULL );
	return had;
}

size_t uf::graph::spawn( pod::Graph& graph, int32_t index ) {
	if ( graph.released || !graph.home || !flagged( graph, index ) ) return 0;
	// topmost despawned node is made a child of its parent's entity, with what is below it
	const auto& above = graph.model->nodes;
	while ( above[index].parent >= 0 && above[index].parent != index && flagged( graph, above[index].parent ) ) index = above[index].parent;
	const auto& node = above[index];
	uf::Object* parent = NULL;
	if ( node.parent >= 0 && node.parent < (int32_t) above.size() && node.parent != index ) parent = uf::graph::entityOf( graph, node.parent );
	if ( !parent ) parent = graph.rootEntity;
	if ( !parent ) return 0;

	auto& holder = uf::graph::holderOf( graph );
	auto& drawn = holder.getComponent<uf::graph::Drawn>();
	uf::stl::vector<int32_t> nodes;
	subtree( graph, index, nodes );
	{
		std::lock_guard<std::mutex> lock( *holder.getComponent<uf::graph::Resources>().mutex );
		uf::graph::process( graph, index, *parent );
	}
	size_t made = 0;
	if ( auto* top = uf::graph::entityOf( graph, index ) ) {
		top->process( []( uf::Entity* entity ) { if ( !entity->isValid() ) entity->initialize(); } );
	}
	// a ragdoll's joints made again have no bodies: its bodies made again, of where its joints are, as its `graph.physics.ragdoll` says now
	if ( auto* animator = uf::animator::of( graph ); animator && ( animator->ragdolled || animator->rigging.physics.ragdoll ) && std::any_of( nodes.begin(), nodes.end(), [&]( int32_t each ) { return uf::animator::jointOf( animator, each ) != nullptr; } ) ) {
		uf::graph::ragdoll( graph, false );
		uf::graph::ragdoll( graph, animator->rigging.physics.ragdoll );
	}
	auto& instance = *uf::graph::instanceOf( graph ); // (one is out: it has one)
	const auto& model = *graph.model;
	for ( int32_t each : nodes ) {
		const auto& n = model.nodes[each];
		instance.despawned.erase( uf::graph::keyOf( graph, each ) );
		if ( !instance.entityOf( each ) ) continue;
		++made;
		if ( 0 <= n.mesh && n.mesh < (int32_t) model.primitives.size() ) {
			uf::graph::touch( drawn, model.primitives[n.mesh] );
			uf::graph::reload( graph, n );
		}
	}
	drawn.stale = true;
	uf::renderer::states::rebuild = true;
	uf::scene::getCurrentScene().invalidateGraph();
	return made;
}
