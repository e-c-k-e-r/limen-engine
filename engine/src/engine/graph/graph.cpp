// graph entry points of the frame: initialize, update, the graphs woken

#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>
#include "../ext/baking/behavior.h"

#include "graph_internal.h"

using namespace graphdetail;

// to-do: fix LOD1+ breaking

size_t uf::graph::initialBufferElements = 1024;

uf::graph::Model& uf::graph::ownModel( pod::Graph& graph ) {
	if ( graph.model.use_count() > 1 ) graph.model = std::make_shared<uf::graph::Model>( *graph.model );
	return const_cast<uf::graph::Model&>( *graph.model ); // (each is made as a Model, not a const one)
}

void uf::graph::initialize( pod::Graph& graph ) {
	// baked: its baker (read as its instance was made) is bound to its root
	if ( auto* root = graph.rootEntity; root->hasComponent<ext::BakingBehavior::Metadata>() && root->getComponent<ext::BakingBehavior::Metadata>().active ) uf::instantiator::bind( "BakingBehavior", *root );

	if ( !graph.rootEntity->isValid() ) graph.rootEntity->initialize();
	graph.rootEntity->process([&]( uf::Entity* entity ) {
		if ( !entity->isValid() ) entity->initialize();
	});

	// the scene's player, at its spawn, made now (on the main thread, as its graph is put on its entity: under the scene, so a graph made again does not
	// take it), unless the scene has one
	auto& scene = uf::scene::getCurrentScene();
	if ( !scene.findByName( "Player" ) ) {
		int32_t spawnID = -1;
		uf::stl::vector<int32_t> spawns;
		for ( int32_t nodeID = 0; nodeID < (int32_t) graph.model->nodes.size(); ++nodeID ) {
			const auto& name = uf::graph::nameOf( graph, nodeID );
			if ( name == "info_player_start" ) spawnID = nodeID;
			else if ( name.starts_with( "info_player_" ) ) spawns.emplace_back( nodeID );
		}
		if ( spawnID == -1 && !spawns.empty() ) spawnID = uf::stl::random( spawns );
		// graph's `player`, else the one next to the scene, else stock (a bare path hits every mount's cache)
		uf::graph::PlayerSpawn said;
		uf::description::load( uf::graph::layersOf( graph ), uf::graph::PlayerSpawn::properties(), &said );
		uf::stl::string playerFilename = "ent://player.json";
		if ( !said.player.empty() ) playerFilename = said.player;
		else {
			const uf::stl::string sceneRoot = scene.getComponent<uf::ObjectBehavior::Metadata>().system.root;
			const uf::stl::string own = sceneRoot.empty() ? uf::stl::string() : uf::io::resolveURI( "./player.json", sceneRoot );
			if ( !own.empty() && uf::io::exists( own ) ) playerFilename = own;
		}
		auto flatten = spawnID >= 0 ? uf::transform::fromMatrix( uf::graph::placeOf( graph, spawnID ) ) : pod::Transform<>{};
		flatten.position.y += 1;
		auto& player = scene.loadChild( playerFilename, false );
		player.getComponent<pod::Transform<>>() = flatten;
		player.initialize();
	}

	// its skinned, meshed nodes' bodies: a ragdoll, where it says so
	if ( auto* animator = uf::animator::of( graph ); animator && animator->rigging.physics.ragdoll ) for ( const auto& node : graph.model->nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) uf::graph::rigRagdoll( graph, node );

	scene.invalidateGraph();
}

void uf::graph::wakeGraphs() {
	auto& holder = uf::graph::currentHolder();
	auto graph = uf::scene::getCurrentScene().getGraph();
	for ( auto* entity : graph ) {
		if ( !entity->hasComponent<pod::Graph>() ) continue;
		if ( &uf::graph::holderOf( entity->getComponent<pod::Graph>() ) == &holder ) entity->wake();
	}
}

void uf::graph::update( pod::Graph& graph ) {
	return update( graph, uf::physics::time::delta );
}
void uf::graph::update( pod::Graph& graph, float delta ) {
	// get last update time
	if ( graph.streams.enabled && graph.streams.hash != 0 && uf::time::current - graph.streams.lastUpdate > graph.streams.every ) {
		graph.streams.lastUpdate = uf::time::current;
		uf::graph::reload( graph );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( graph, delta );
	}
}
