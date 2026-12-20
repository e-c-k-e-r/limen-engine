// graph entry points of the frame: initialize, tick, render

#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/residency.h>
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
	// its baker's settings: what it is said to be says of them (`graph.baking.*`, kept on its root entity whether it is baked or not), its pages as many
	// as its draws have; baked: its baker is bound to it
	{
		if ( graph.settings.baking.active ) uf::instantiator::bind( "BakingBehavior", *graph.rootEntity );
		auto& baker = graph.rootEntity->getComponent<ext::BakingBehavior::Metadata>();
		uf::description::load( uf::graph::layersOf( graph ), ext::BakingBehavior::Metadata::ofGraph(), &baker );
		baker.root = uf::io::directory( graph.name );
		baker.max.layers = graph.model->lightmaps.pages;
		baker.loaded();
	}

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
		uf::stl::string playerFilename = "ent://player.json";
		if ( !graph.settings.player.empty() ) playerFilename = graph.settings.player;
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

namespace {
	void wakeGraphs( pod::Graph::Storage& storage ) {
		auto graph = uf::scene::getCurrentScene().getGraph();
		for ( auto* entity : graph ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			if ( &uf::graph::getStorage( entity->getComponent<pod::Graph>() ) == &storage ) entity->wake();
		}
	}
}

#if !UF_ENV_DREAMCAST
namespace {
	// `engine.scenes.gi.reach` makes the static grid follow the eye, the world ring tells it, else it's saved once
	void followEye( uf::Scene& scene ) {
		if ( !uf::renderer::caps().gi || uf::gi::reach() <= 0.0f ) return;
		static uf::stl::unordered_map<uint32_t, std::pair<size_t, bool>> known;
		auto& controller = scene.getController();
		if ( !controller.hasComponent<pod::Transform<>>() ) return;
		const pod::Vector3f eye = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position;
		for ( auto entity : scene.getGraph() ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			auto& graph = entity->getComponent<pod::Graph>();
			const auto& model = *graph.model;
			if ( model.nodes.empty() || graph.released ) continue;
			auto& seen = known[uf::graph::tokenOf( graph )];
			if ( seen.first != model.nodes.size() ) {
				seen.first = model.nodes.size(); seen.second = false;
				for ( const auto& node : model.nodes ) if ( 0 <= node.mesh && uf::graph::isStaticWorld( graph, node ) ) { seen.second = true; break; }
			}
			if ( !seen.second ) continue;
			pod::Vector3f at = eye;
			if ( entity->hasComponent<pod::Transform<>>() ) at = at - uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
			uf::gi::follow( graph, at );
		}
	}
}
#endif

void uf::graph::tick() {
	auto& scene = uf::scene::getCurrentScene();
#if !UF_ENV_DREAMCAST
	followEye( scene );
#endif

	return uf::graph::tick( scene ); // (the scene's storage, the one there is)
}
void uf::graph::tick( uf::Object& object ) {
	auto& storage = uf::graph::getStorage( object );
	// no graph component check, the scene ticks the shared storage
	storage.shouldRebind = uf::graph::tick( storage );
	if ( storage.shouldRebind ) ::wakeGraphs( storage );
}

void uf::graph::update( pod::Graph& graph ) {
	return update( graph, uf::physics::time::delta );
}
void uf::graph::update( pod::Graph& graph, float delta ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );

	// get last update time
	if ( graph.settings.stream.enabled && graph.settings.stream.hash != 0 && uf::time::current - graph.settings.stream.lastUpdate > graph.settings.stream.every ) {
		graph.settings.stream.lastUpdate = uf::time::current;
		uf::graph::reload( graph );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( graph, delta );
	}
}
