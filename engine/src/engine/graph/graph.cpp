// graph entry points of the frame: an instance entered, update, the instances woken

#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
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

namespace {
	// a published model may be read by other threads: change an unpublished copy; an unpublished one belongs to its import and instance, one thread
	uf::graph::Model& own( std::shared_ptr<const uf::graph::Model>& model ) {
		if ( model->published ) {
			auto copy = std::make_shared<uf::graph::Model>( *model );
			copy->published = false;
			model = std::move( copy );
		}
		return const_cast<uf::graph::Model&>( *model ); // every model is created non-const
	}
}
uf::graph::Model& uf::graph::ownModel( uf::graph::ImportContext& import ) { return ::own( import.model ); }
uf::graph::Model& uf::graph::ownModel( uf::Object& root ) { return ::own( root.getComponent<uf::graph::Instance>().model ); }

uf::graph::Staged::~Staged() {
	if ( root ) root->queueDeletion(); // never entered, so nothing holds it; its store goes with its import
}

namespace {
	// a staged root component moved onto the entity, the same object so pointers to it hold; the entity's own is destroyed
	template<typename T> void moveOnto( uf::Object& from, uf::Object& to ) {
		if ( !from.hasComponent<T>() ) return;
		auto userdata = from.template detachComponent<T>();
		to.moveComponent( userdata );
		uf::pointeredUserdata::destroy( uf::component::memoryPool, userdata ); // `to`'s old one, swapped out
	}
	// starts the node entities that entered, in child order, not its other children like the player; spawns the scene's player if it has none; its ragdoll
	void start( uf::Object& root, const uf::Entity::container_t& entered ) {
		// baked: bind its baker, read with its instance, to its root; an already started root starts it now
		if ( root.hasComponent<ext::BakingBehavior::Metadata>() && root.getComponent<ext::BakingBehavior::Metadata>().active ) {
			const auto found = uf::instantiator::behaviors->find( "BakingBehavior" );
			if ( found != uf::instantiator::behaviors->end() && !root.hasBehavior( found->second ) ) {
				root.addBehavior( found->second );
				if ( root.isValid() ) found->second.initialize( root );
			}
		}

		if ( !root.isValid() ) root.initialize();
		for ( auto* entity : entered ) entity->process( []( uf::Entity* each ) { if ( !each->isValid() ) each->initialize(); } );
		uf::animator::anchorAll( root ); // what an anchor puts under a bone, now the bone can be made

		// the scene's own instance, its map, spawns the scene's player at its spawn unless the scene has one (one under the scene, a prop or another
		// file's map, spawns none); under the scene, so a rebuilt instance does not take it
		const auto& model = uf::graph::modelOf( root );
		auto& scene = uf::scene::getCurrentScene();
		if ( (const uf::Entity*) &root == (const uf::Entity*) &scene && !scene.findByName( "Player" ) ) {
			int32_t spawnID = -1;
			uf::stl::vector<int32_t> spawns;
			for ( int32_t nodeID = 0; nodeID < (int32_t) model.nodes.size(); ++nodeID ) {
				const auto& name = uf::graph::nameOf( model, nodeID );
				if ( name == "info_player_start" ) spawnID = nodeID;
				else if ( name.starts_with( "info_player_" ) ) spawns.emplace_back( nodeID );
			}
			if ( spawnID == -1 && !spawns.empty() ) spawnID = uf::stl::random( spawns );
			// graph's `player`, else the one next to the scene, else stock; a bare path hits every mount's cache
			uf::graph::PlayerSpawn playerSpawn;
			uf::description::load( uf::graph::layersOf( root ), uf::graph::PlayerSpawn::properties(), &playerSpawn );
			uf::stl::string playerFilename = "ent://player.json";
			if ( !playerSpawn.player.empty() ) playerFilename = playerSpawn.player;
			else {
				const uf::stl::string sceneRoot = scene.getComponent<uf::ObjectBehavior::Metadata>().system.root;
				const uf::stl::string own = sceneRoot.empty() ? uf::stl::string() : uf::io::resolveURI( "./player.json", sceneRoot );
				if ( !own.empty() && uf::io::exists( own ) ) playerFilename = own;
			}
			auto flatten = spawnID >= 0 ? uf::transform::fromMatrix( uf::graph::placeOf( model, spawnID ) ) : pod::Transform<>{};
			flatten.position.y += 1;
			auto& player = scene.loadChild( playerFilename, false );
			player.getComponent<uf::description::Origin>().fromFile = true; // its file is its ID: the editor saves it into the scene's own player.json
			player.getComponent<pod::Transform<>>() = flatten;
			player.initialize();
		}

		// a ragdoll of its skinned, meshed nodes, when enabled
		if ( auto* animator = uf::animator::of( root ); animator && animator->rigging.physics.ragdoll ) for ( const auto& node : model.nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) uf::animator::rigRagdoll( root, node );

		scene.invalidateGraph();
	}
}
bool uf::graph::place( uf::graph::ImportContext& import, uf::Object& root ) {
	// the scene, or the import's own store
	auto& holder = import.importer.ownStore && import.store ? *import.store : uf::graph::currentHolder();
	auto& resources = holder.getComponent<uf::graph::Resources>();
	{
		std::lock_guard<std::mutex> lock( *resources.mutex );
		if ( import.taken ) {
			// a built model taken at read: its names may have been released since with the graphs that had them
			if ( !graphdetail::share( resources, *import.model ) ) return false;
		} else if ( !import.sharedAs.empty() && &holder != import.store.get() ) {
			// another read of the same model entered first: take its build, drop what this one read; an own store has it already
			const auto found = resources.shared.models.find( import.sharedAs );
			auto model = found != resources.shared.models.end() ? found->second.lock() : nullptr;
			if ( model && model->built && !model->tagged && graphdetail::share( resources, *model ) ) {
				import.model = std::move( model );
				import.taken = true;
				import.store = nullptr;
			}
		}
	}
	// what it read merged into the scene's, unless it keeps its own store
	if ( !import.taken && &holder != import.store.get() ) uf::graph::import( import );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	uf::graph::initialize( holder.getComponent<uf::graph::Drawn>() );
	if ( !import.model->built ) graphdetail::placeModel( import, holder );
	// built: shared, unless it read nothing
	if ( !import.taken && !import.sharedAs.empty() && !import.model->nodes.empty() ) {
		auto& models = resources.shared.models;
		std::erase_if( models, []( const auto& pair ) { return pair.second.expired(); } );
		uf::graph::ownModel( import ).published = true;
		models[import.sharedAs] = import.model;
	}
	// its hold: its holder, the resources' lock as a liveness token, and the import's own store if any
	auto& instance = root.getComponent<uf::graph::Instance>();
	instance.model = import.model;
	instance.hold.home = &holder;
	instance.hold.alive = resources.mutex;
	instance.hold.own = &holder == import.store.get() ? import.store : nullptr;
	return true;
}
bool uf::graph::enter( uf::Object& root, uf::graph::Staged& staged ) {
	if ( !staged.root ) return false;
	if ( !uf::graph::place( staged.import, *staged.root ) ) { staged.again = true; return false; }
	uf::Object& stage = *std::exchange( staged.root, nullptr );

	// a second graph asset on one entity replaces the first's instance, which lets go of what it held and its node entities
	if ( uf::graph::instanceOf( root ) ) uf::graph::unload( root );
	// its root components onto its entity
	::moveOnto<uf::graph::Instance>( stage, root );
	::moveOnto<uf::graph::Importer>( stage, root );
	::moveOnto<uf::graph::Streaming>( stage, root );
	::moveOnto<uf::graph::DrawDefaults>( stage, root );
	::moveOnto<uf::graph::LightDefaults>( stage, root );
	::moveOnto<ext::BakingBehavior::Metadata>( stage, root );
	// its node entities move from the staging root to it, transforms re-parented
	auto& from = stage.getComponent<pod::Transform<>>();
	auto& to = root.getComponent<pod::Transform<>>();
	auto children = stage.getChildren();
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
	delete &stage; // emptied, never started, unreferenced
	// what the game removed before its asset was read again stays out, never started
	if ( const auto* removed = std::as_const( root ).getComponentPointer<uf::graph::Removed>() ) {
		auto* instance = uf::graph::instanceOf( root );
		if ( instance && removed->uri == instance->uri ) {
			instance->gone.insert( removed->gone.begin(), removed->gone.end() );
			for ( int32_t index = 0; index < (int32_t) instance->entities.size(); ++index ) if ( auto* entity = instance->entityOf( index ); entity && uf::graph::gone( root, index ) ) entity->queueDeletion();
			std::erase_if( children, []( uf::Entity* child ) { return child->as<uf::Object>().getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion; } );
		}
		root.deleteComponent<uf::graph::Removed>();
	}

	{
		std::lock_guard<std::mutex> lock( *uf::graph::ofHolder<uf::graph::Resources>( root ).mutex );
		graphdetail::enterScene( root );
	}
	if ( uf::animator::of( root ) ) uf::animator::list( root ); // animated with the scene's others, uf::animator::tick
	::start( root, children );
	// its draws, bodies and mesh reads, now its node entities are set up; each is drawn and given a body once its mesh is in
	uf::graph::reload( root );
	return true;
}

void uf::graph::unload( uf::Object& root ) {
	auto* instance = uf::graph::instanceOf( root );
	if ( !instance ) return;
	uf::animator::unlist( root );
	uf::graph::release( *instance );
	// what the game removed stays removed in the instance read again on it, uf::graph::enter
	if ( !instance->gone.empty() ) root.getComponent<uf::graph::Removed>() = { instance->uri, std::move( instance->gone ) };
	// only top entities: their descendants go with them, a detached one too
	for ( auto* entity : instance->entities ) if ( entity && entity != &root && ( !entity->hasParent() || &entity->getParent() == &root ) ) entity->queueDeletion();
	for ( auto uid : instance->survivors ) if ( auto* survivor = uf::Entity::find( uid ); survivor && survivor->hasParent() && &survivor->getParent() == &root ) survivor->queueDeletion();
	// its baker goes with it
	if ( const auto found = uf::instantiator::behaviors->find( "BakingBehavior" ); found != uf::instantiator::behaviors->end() && root.hasBehavior( found->second ) ) {
		if ( root.isValid() ) found->second.destroy( root );
		root.removeBehavior( found->second );
	}
	root.deleteComponent<uf::graph::Instance>();
	root.deleteComponent<uf::graph::Importer>();
	root.deleteComponent<uf::graph::Streaming>();
	root.deleteComponent<uf::graph::DrawDefaults>();
	root.deleteComponent<uf::graph::LightDefaults>();
	root.deleteComponent<ext::BakingBehavior::Metadata>();
	root.deleteComponent<uf::Animator>();
	root.deleteComponent<uf::sound::Schemas>(); // holds the model's description
}

void uf::graph::update( uf::Object& root ) {
	// a streamed root reloads every `every` seconds
	if ( const auto& streams = uf::graph::streamsOf( root ); streams.enabled && streams.hash != 0 && uf::time::current - streams.lastUpdate > streams.every ) {
		root.getComponent<uf::graph::Streaming>().lastUpdate = uf::time::current;
		uf::graph::reload( root );
	}
}
