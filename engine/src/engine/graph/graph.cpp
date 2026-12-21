// graph entry points of the frame: an instance entered, update, the instances woken

#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/instantiator/instantiator.h>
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

uf::graph::Model& uf::graph::ownModel( uf::graph::ImportContext& import ) {
	if ( import.model.use_count() > 1 ) import.model = std::make_shared<uf::graph::Model>( *import.model );
	return const_cast<uf::graph::Model&>( *import.model ); // (each is made as a Model, not a const one)
}
uf::graph::Model& uf::graph::ownModel( uf::Object& root ) {
	auto& instance = root.getComponent<uf::graph::Instance>();
	if ( instance.model.use_count() > 1 ) instance.model = std::make_shared<uf::graph::Model>( *instance.model );
	return const_cast<uf::graph::Model&>( *instance.model ); // (each is made as a Model, not a const one)
}

namespace {
	// a root component of a staged instance moved onto its entity: the same object (what holds it still does); one the entity had of its own goes
	template<typename T> void moveOnto( uf::Object& from, uf::Object& to ) {
		if ( !from.hasComponent<T>() ) return;
		auto userdata = from.template detachComponent<T>();
		to.moveComponent( userdata );
		uf::pointeredUserdata::destroy( uf::component::memoryPool, userdata ); // (what `to` had: swapped out)
	}
	// its nodes' entities that entered under it started, in the order they are under it (its other children are not its: the player, a scene's other
	// files), the scene's player made at its spawn where the scene has none, its ragdoll
	void start( uf::Object& root, const uf::Entity::container_t& entered ) {
		// baked: its baker (read as its instance was made) is bound to its root (one started already starts it now)
		if ( root.hasComponent<ext::BakingBehavior::Metadata>() && root.getComponent<ext::BakingBehavior::Metadata>().active ) {
			const auto found = uf::instantiator::behaviors->find( "BakingBehavior" );
			if ( found != uf::instantiator::behaviors->end() && !root.hasBehavior( found->second ) ) {
				root.addBehavior( found->second );
				if ( root.isValid() ) found->second.initialize( root );
			}
		}

		if ( !root.isValid() ) root.initialize();
		for ( auto* entity : entered ) entity->process( []( uf::Entity* each ) { if ( !each->isValid() ) each->initialize(); } );

		// the scene's player, at its spawn, made now (on the main thread, as its instance enters: under the scene, so an instance made again does not take
		// it), unless the scene has one
		const auto& model = uf::graph::modelOf( root );
		auto& scene = uf::scene::getCurrentScene();
		if ( !scene.findByName( "Player" ) ) {
			int32_t spawnID = -1;
			uf::stl::vector<int32_t> spawns;
			for ( int32_t nodeID = 0; nodeID < (int32_t) model.nodes.size(); ++nodeID ) {
				const auto& name = uf::graph::nameOf( model, nodeID );
				if ( name == "info_player_start" ) spawnID = nodeID;
				else if ( name.starts_with( "info_player_" ) ) spawns.emplace_back( nodeID );
			}
			if ( spawnID == -1 && !spawns.empty() ) spawnID = uf::stl::random( spawns );
			// graph's `player`, else the one next to the scene, else stock (a bare path hits every mount's cache)
			uf::graph::PlayerSpawn said;
			uf::description::load( uf::graph::layersOf( root ), uf::graph::PlayerSpawn::properties(), &said );
			uf::stl::string playerFilename = "ent://player.json";
			if ( !said.player.empty() ) playerFilename = said.player;
			else {
				const uf::stl::string sceneRoot = scene.getComponent<uf::ObjectBehavior::Metadata>().system.root;
				const uf::stl::string own = sceneRoot.empty() ? uf::stl::string() : uf::io::resolveURI( "./player.json", sceneRoot );
				if ( !own.empty() && uf::io::exists( own ) ) playerFilename = own;
			}
			auto flatten = spawnID >= 0 ? uf::transform::fromMatrix( uf::graph::placeOf( model, spawnID ) ) : pod::Transform<>{};
			flatten.position.y += 1;
			auto& player = scene.loadChild( playerFilename, false );
			player.getComponent<pod::Transform<>>() = flatten;
			player.initialize();
		}

		// its skinned, meshed nodes' bodies: a ragdoll, where it says so
		if ( auto* animator = uf::animator::of( root ); animator && animator->rigging.physics.ragdoll ) for ( const auto& node : model.nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) uf::graph::rigRagdoll( root, node );

		scene.invalidateGraph();
	}
}
bool uf::graph::enter( uf::Object& root ) {
	auto* staged = root.hasComponent<uf::graph::Staged>() ? &root.getComponent<uf::graph::Staged>() : NULL;
	if ( !staged || staged->roots.empty() ) return false;
	uf::Object& stage = *staged->roots.front();
	staged->roots.erase( staged->roots.begin() );
	if ( staged->roots.empty() ) root.deleteComponent<uf::graph::Staged>();

	// its root components onto its entity (a second graph asset of one entity overwrites the first's instance, as one component did)
	::moveOnto<uf::graph::Instance>( stage, root );
	::moveOnto<uf::graph::Importer>( stage, root );
	::moveOnto<uf::graph::Exporter>( stage, root );
	::moveOnto<uf::graph::Streaming>( stage, root );
	::moveOnto<uf::graph::DrawDefaults>( stage, root );
	::moveOnto<uf::graph::LightDefaults>( stage, root );
	::moveOnto<ext::BakingBehavior::Metadata>( stage, root );
	::moveOnto<uf::Animator>( stage, root );
	// its nodes' entities under it, placed under it as they were under the root they were made under, its instance's
	auto& from = stage.getComponent<pod::Transform<>>();
	auto& to = root.getComponent<pod::Transform<>>();
	const auto children = stage.getChildren();
	for ( auto* child : children ) {
		root.moveChild( *child );
		auto& transform = child->getComponent<pod::Transform<>>();
		if ( transform.reference == &from ) transform.reference = &to;
	}
	if ( auto* instance = uf::graph::instanceOf( root ) ) for ( auto* entity : instance->entities ) {
		if ( !entity || !entity->hasComponent<uf::graph::Part>() ) continue;
		auto& part = entity->getComponent<uf::graph::Part>();
		if ( part.root == &stage ) part.root = &root;
	}
	delete &stage; // (none of it is left: never started, nothing holds it)

	::start( root, children );
	return true;
}

void uf::graph::unload( uf::Object& root ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( !instance ) return;
	uf::graph::release( *instance );
	// (those under another of its entities go with it)
	for ( auto* entity : instance->entities ) if ( entity && entity != &root && entity->hasParent() && &entity->getParent() == &root ) entity->queueDeletion();
	for ( auto uid : instance->survivors ) if ( auto* survivor = uf::Entity::find( uid ); survivor && survivor->hasParent() && &survivor->getParent() == &root ) survivor->queueDeletion();
	// its baker goes with it (what it bound to bake)
	if ( const auto found = uf::instantiator::behaviors->find( "BakingBehavior" ); found != uf::instantiator::behaviors->end() && root.hasBehavior( found->second ) ) {
		if ( root.isValid() ) found->second.destroy( root );
		root.removeBehavior( found->second );
	}
	root.deleteComponent<uf::graph::Instance>();
	root.deleteComponent<uf::graph::Importer>();
	root.deleteComponent<uf::graph::Exporter>();
	root.deleteComponent<uf::graph::Streaming>();
	root.deleteComponent<uf::graph::Deltas>();
	root.deleteComponent<uf::graph::DrawDefaults>();
	root.deleteComponent<uf::graph::LightDefaults>();
	root.deleteComponent<ext::BakingBehavior::Metadata>();
	root.deleteComponent<uf::Animator>();
}

void uf::graph::wakeGraphs() {
	auto& holder = uf::graph::currentHolder();
	auto graph = uf::scene::getCurrentScene().getGraph();
	for ( auto* entity : graph ) {
		if ( !entity->hasComponent<uf::graph::Instance>() ) continue;
		if ( &uf::graph::holderOf( *entity ) == &holder ) entity->wake();
	}
}

void uf::graph::update( uf::Object& root ) {
	return update( root, uf::physics::time::delta );
}
void uf::graph::update( uf::Object& root, float delta ) {
	// its reload, every `every` seconds of what it streams (a root with none: nothing)
	if ( const auto& said = uf::graph::streamsOf( root ); said.enabled && said.hash != 0 && uf::time::current - said.lastUpdate > said.every ) {
		root.getComponent<uf::graph::Streaming>().lastUpdate = uf::time::current;
		uf::graph::reload( root );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( root, delta );
	}
}
