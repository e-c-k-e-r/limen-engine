// graph entry points of the frame: an instance entered, update, the instances woken

#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/importer.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

#include <limen/engine/ext.h>
#include "../baking/behavior.h"

#include "graph_internal.h"

using namespace graphdetail;

// to-do: fix LOD1+ breaking

namespace {
	// a published model may be read by other threads: change an unpublished copy; an unpublished one belongs to its import and instance, one thread
	limen::graph::Model& own( std::shared_ptr<const limen::graph::Model>& model ) {
		if ( model->published ) {
			auto copy = std::make_shared<limen::graph::Model>( *model );
			copy->published = false;
			model = std::move( copy );
		}
		return const_cast<limen::graph::Model&>( *model ); // every model is created non-const
	}
}
limen::graph::Model& limen::graph::ownModel( limen::graph::ImportContext& import ) { return ::own( import.model ); }
limen::graph::Model& limen::graph::ownModel( limen::Object& root ) { return ::own( root.getComponent<limen::graph::Instance>().model ); }

limen::graph::Staged::~Staged() {
	if ( root ) root->queueDeletion(); // never entered, so nothing holds it; its store goes with its import
}

namespace {
	// a staged root component moved onto the entity, the same object so pointers to it hold; the entity's own is destroyed
	template<typename T> void moveOnto( limen::Object& from, limen::Object& to ) {
		if ( !from.hasComponent<T>() ) return;
		auto userdata = from.template detachComponent<T>();
		to.moveComponent( userdata );
		limen::userdata::destroy( limen::component::memoryPool, userdata ); // `to`'s old one, swapped out
	}
	// starts the node entities that entered, in child order, not its other children like the player; spawns the scene's player if it has none; its ragdoll
	void start( limen::Object& root, const limen::Entity::container_t& entered ) {
		// baked: bind its baker, read with its instance, to its root; an already started root starts it now
		if ( root.hasComponent<limen::BakingBehavior::State>() && root.getComponent<limen::BakingBehavior::State>().active ) {
			if ( const auto* found = limen::instantiator::behaviorOf( "BakingBehavior" ); found && !root.hasBehavior( *found ) ) {
				root.addBehavior( *found );
				if ( root.isValid() ) found->initialize( root );
			}
		}

		if ( !root.isValid() ) root.initialize();
		for ( auto* entity : entered ) entity->process( []( limen::Entity* each ) { if ( !each->isValid() ) each->initialize(); } );
		limen::animator::anchorAll( root ); // what an anchor puts under a bone, now the bone can be made

		// the scene's own instance, its map, spawns the scene's player at its spawn unless the scene has one (one under the scene, a prop or another
		// file's map, spawns none); under the scene, so a rebuilt instance does not take it
		const auto& model = limen::graph::modelOf( root );
		auto& scene = limen::scene::current();
		if ( (const limen::Entity*) &root == (const limen::Entity*) &scene && !scene.findByName( "Player" ) ) {
			int32_t spawnID = -1;
			limen::stl::vector<int32_t> spawns;
			for ( int32_t nodeID = 0; nodeID < (int32_t) model.nodes.size(); ++nodeID ) {
				const auto& name = limen::graph::nameOf( model, nodeID );
				if ( name == "info_player_start" ) spawnID = nodeID;
				else if ( name.starts_with( "info_player_" ) ) spawns.emplace_back( nodeID );
			}
			if ( spawnID == -1 && !spawns.empty() ) spawnID = limen::stl::random( spawns );
			// graph's `player`, else the one next to the scene, else stock; a bare path hits every mount's cache
			limen::graph::PlayerSpawn playerSpawn;
			limen::description::load( limen::graph::layersOf( root ), limen::graph::PlayerSpawn::properties(), &playerSpawn );
			limen::stl::string playerFilename = "ent://player.json";
			if ( !playerSpawn.player.empty() ) playerFilename = playerSpawn.player;
			else {
				const limen::stl::string sceneRoot = scene.getComponent<limen::ObjectBehavior::State>().system.root;
				const limen::stl::string own = sceneRoot.empty() ? limen::stl::string() : limen::io::resolveURI( "./player.json", sceneRoot );
				if ( !own.empty() && limen::io::exists( own ) ) playerFilename = own;
			}
			auto flatten = spawnID >= 0 ? limen::transform::fromMatrix( limen::graph::placeOf( model, spawnID ) ) : pod::Transform<>{};
			flatten.position.y += 1;
			auto& player = scene.loadChild( playerFilename, false );
			player.getComponent<limen::description::Origin>().fromFile = true; // its file is its ID: the editor saves it into the scene's own player.json
			// where it is and which way it faces, not its size: a marker's scale is the marker's (System Shock 2's HYDRO1 and 2 Starting Points are
			// twice as tall, HYDRO3's a quarter the size)
			flatten.scale = player.getComponent<pod::Transform<>>().scale;
			player.getComponent<pod::Transform<>>() = flatten;
			player.initialize();
		}

		// a ragdoll of its skinned, meshed nodes, when enabled, else bodies that follow its bones
		if ( auto* animator = limen::animator::of( root ); animator && animator->rigging.physics.ragdoll ) {
			for ( const auto& node : model.nodes ) if ( node.skin >= 0 && node.mesh >= 0 ) limen::animator::rigRagdoll( root, node );
		} else limen::animator::rigFollowers( root );

		scene.invalidateGraph();
	}
}
bool limen::graph::place( limen::graph::ImportContext& import, limen::Object& root ) {
	// the scene, or the import's own store
	auto& holder = import.importer.ownStore && import.store ? *import.store : limen::graph::currentHolder();
	auto& resources = holder.getComponent<limen::graph::Resources>();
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
				// its node entities were made from what it read: described by the build it takes instead, node for node (the same model read
				// alike), or what it read kept with it where they differ
				if ( auto* instance = limen::graph::instanceOf( root ) ) {
					const bool alike = model->nodes.size() == import.model->nodes.size();
					for ( int32_t index = 0; index < (int32_t) instance->entities.size(); ++index ) {
						auto* entity = instance->entityOf( index );
						auto* origin = entity ? limen::description::originOf( *entity ) : nullptr;
						if ( !origin || index >= (int32_t) import.model->nodes.size() || origin->description != import.model->nodes[index].description ) continue;
						if ( alike && model->nodes[index].description ) origin->description = model->nodes[index].description;
						else instance->described = import.model;
					}
				}
				import.model = std::move( model );
				import.taken = true;
				import.store = nullptr;
			}
		}
	}
	// what it read merged into the scene's, unless it keeps its own store
	if ( !import.taken && &holder != import.store.get() ) limen::graph::import( import );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	limen::graph::initialize( holder.getComponent<limen::graph::Drawn>() );
	if ( !import.model->built ) graphdetail::placeModel( import, holder );
	// built: shared, unless it read nothing
	if ( !import.taken && !import.sharedAs.empty() && !import.model->nodes.empty() ) {
		auto& models = resources.shared.models;
		std::erase_if( models, []( const auto& pair ) { return pair.second.expired(); } );
		limen::graph::ownModel( import ).published = true;
		models[import.sharedAs] = import.model;
	}
	// its hold: its holder, the resources' lock as a liveness token, and the import's own store if any
	auto& instance = root.getComponent<limen::graph::Instance>();
	instance.model = import.model;
	instance.hold.home = &holder;
	instance.hold.alive = resources.mutex;
	instance.hold.own = &holder == import.store.get() ? import.store : nullptr;
	return true;
}
bool limen::graph::enter( limen::Object& root, limen::graph::Staged& staged ) {
	if ( !staged.root ) return false;
	if ( !limen::graph::place( staged.import, *staged.root ) ) { staged.again = true; return false; }
	limen::Object& stage = *std::exchange( staged.root, nullptr );

	// a second graph asset on one entity replaces the first's instance, which lets go of what it held and its node entities
	if ( limen::graph::instanceOf( root ) ) limen::graph::unload( root );
	// its root components onto its entity
	::moveOnto<limen::graph::Instance>( stage, root );
	::moveOnto<limen::graph::Importer>( stage, root );
	::moveOnto<limen::graph::Streaming>( stage, root );
	::moveOnto<limen::graph::DrawDefaults>( stage, root );
	::moveOnto<limen::graph::LightDefaults>( stage, root );
	::moveOnto<limen::BakingBehavior::State>( stage, root );
	// its node entities move from the staging root to it, transforms re-parented
	auto& from = stage.getComponent<pod::Transform<>>();
	auto& to = root.getComponent<pod::Transform<>>();
	auto children = stage.getChildren();
	for ( auto* child : children ) {
		root.moveChild( *child );
		auto& transform = child->getComponent<pod::Transform<>>();
		if ( transform.reference == &from ) transform.reference = &to;
	}
	if ( auto* instance = limen::graph::instanceOf( root ) ) for ( auto* entity : instance->entities ) {
		if ( !entity || !entity->hasComponent<limen::graph::Part>() ) continue;
		auto& part = entity->getComponent<limen::graph::Part>();
		if ( part.root == &stage ) part.root = &root;
	}
	delete &stage; // emptied, never started, unreferenced
	// what the game removed before its asset was read again stays out, never started
	if ( const auto* removed = std::as_const( root ).getComponentPointer<limen::graph::Removed>() ) {
		auto* instance = limen::graph::instanceOf( root );
		if ( instance && removed->uri == instance->uri ) {
			instance->gone.insert( removed->gone.begin(), removed->gone.end() );
			for ( int32_t index = 0; index < (int32_t) instance->entities.size(); ++index ) if ( auto* entity = instance->entityOf( index ); entity && limen::graph::gone( root, index ) ) entity->queueDeletion();
			std::erase_if( children, []( limen::Entity* child ) { return child->as<limen::Object>().getComponent<limen::ObjectBehavior::State>().system.markedForDeletion; } );
		}
		root.deleteComponent<limen::graph::Removed>();
	}

	{
		std::lock_guard<std::mutex> lock( *limen::graph::ofHolder<limen::graph::Resources>( root ).mutex );
		graphdetail::enterScene( root );
	}
	if ( limen::animator::of( root ) ) limen::animator::list( root ); // animated with the scene's others, limen::animator::tick
	::start( root, children );
	// its draws, bodies and mesh reads, now its node entities are set up; each is drawn and given a body once its mesh is in
	limen::graph::reload( root );
	return true;
}

void limen::graph::unload( limen::Object& root ) {
	auto* instance = limen::graph::instanceOf( root );
	if ( !instance ) return;
	limen::animator::unlist( root );
	limen::graph::release( *instance );
	// what the game removed stays removed in the instance read again on it, limen::graph::enter
	if ( !instance->gone.empty() ) root.getComponent<limen::graph::Removed>() = { instance->uri, std::move( instance->gone ) };
	// only top entities: their descendants go with them, a detached one too
	for ( auto* entity : instance->entities ) if ( entity && entity != &root && ( !entity->hasParent() || &entity->getParent() == &root ) ) entity->queueDeletion();
	for ( auto uid : instance->survivors ) if ( auto* survivor = limen::Entity::find( uid ); survivor && survivor->hasParent() && &survivor->getParent() == &root ) survivor->queueDeletion();
	// its baker goes with it
	if ( const auto* found = limen::instantiator::behaviorOf( "BakingBehavior" ); found && root.hasBehavior( *found ) ) {
		if ( root.isValid() ) found->destroy( root );
		root.removeBehavior( *found );
	}
	root.deleteComponent<limen::graph::Instance>();
	root.deleteComponent<limen::graph::Importer>();
	for ( const auto& settings : limen::graph::registeredImporterSettings() ) settings.forget( root );
	root.deleteComponent<limen::graph::Streaming>();
	root.deleteComponent<limen::graph::DrawDefaults>();
	root.deleteComponent<limen::graph::LightDefaults>();
	root.deleteComponent<limen::BakingBehavior::State>();
	root.deleteComponent<limen::Animator>();
	root.deleteComponent<limen::sound::Schemas>(); // holds the model's description
}

void limen::graph::update( limen::Object& root ) {
	// a streamed root reloads every `every` seconds
	if ( const auto& streams = limen::graph::streamsOf( root ); streams.enabled && streams.hash != 0 && limen::time::current - streams.lastUpdate > streams.every ) {
		root.getComponent<limen::graph::Streaming>().lastUpdate = limen::time::current;
		limen::graph::reload( root );
	}
}
