#include <limen/engine/property/unclaimed.h>
#include <limen/engine/scene/view.h>
#include <limen/engine/viewpoint/viewpoint.h>
#include <limen/engine/scene/awake.h>
#include <limen/utils/time/time.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/particles/behavior.h>
#include <limen/engine/scene/behavior.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/scene/settings.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/debug/draw.h>
#include <limen/utils/text/world.h>
#include <limen/engine/gui/gui.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/addon/addon.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/description/description.h>
#include <limen/engine/ext.h>
#include <limen/engine/editor/editor.h>
#include <limen/engine/io/io.h>
#include <limen/utils/memory/cow.h>
#include "../feed/behavior.h"
#include <limen/utils/debug/profile.h>
#include "../sky/camera.h"

#include <mutex>
#include <ranges>

LIMEN_OBJECT_REGISTER_BEGIN(limen::Scene)
	LIMEN_OBJECT_REGISTER_BEHAVIOR(limen::ObjectBehavior)
	LIMEN_OBJECT_REGISTER_BEHAVIOR(limen::SceneBehavior)
LIMEN_OBJECT_REGISTER_END()
limen::Scene::Scene() LIMEN_BEHAVIOR_ENTITY_CPP_ATTACH(limen::Scene)

namespace {
	// the player by name and each controller's camera as of its frame, invalidated with the graph; there is one scene at a time
	struct {
		limen::stl::unordered_map<limen::stl::string, std::pair<limen::Entity*, size_t>> controllers;
		limen::stl::unordered_map<size_t, pod::CachedCamera> cameras;
	} cache;

	// the entity list and the behaviours to tick on them, published together as one immutable snapshot
	struct GraphCache {
		// one entity's tick functions, taken from its behaviour graph; run in order
		struct Ticker {
			limen::Object* self;
			limen::stl::vector<pod::Behavior::function_t> functions;
			limen::stl::vector<uint8_t> channels;
			const limen::Component::WakeToken* wake = NULL;
			bool asleep( size_t i ) const { return wake->frozen || ( !channels.empty() && channels[i] != 0xff && wake->sleptAt[channels[i]] == wake->value.load( std::memory_order_seq_cst ) ); }
			bool allAsleep() const {
				if ( wake->frozen ) return true;
				if ( channels.empty() ) return false;
				for ( size_t i = 0; i < channels.size(); ++i ) if ( !asleep( i ) ) return false;
				return true;
			}
		};
		// an entity with something to tick: its ticker indices, -1 none, numbered in tick order; limen::scene::Awake indexes these
		struct Entry {
			const limen::Component::WakeToken* wake = NULL;
			int32_t serial = -1;
			int32_t parallel = -1;
		};

		uint64_t generation = 0;
		limen::stl::vector<limen::Entity*> entities;
		limen::stl::vector<Entry> entries;
		limen::stl::vector<Ticker> serial;
		limen::stl::vector<Ticker> parallel;
		// whether every tick of entry `i` is asleep, so the scheduler can park it
		bool asleep( size_t i ) const {
			const auto& entry = entries[i];
			return ( entry.serial < 0 || serial[entry.serial].allAsleep() ) && ( entry.parallel < 0 || parallel[entry.parallel].allAsleep() );
		}
		limen::stl::vector<limen::Object*> render;
	};
	limen::stl::cow<GraphCache> graphCache;
	// entities that may have a tick, for the list above; only the main thread's scene tick touches them
	limen::scene::Awake& awake = *new limen::scene::Awake;
	uint64_t awakeFor = 0;
	uint64_t generations = 0; // under graphRebuildMutex
	limen::stl::unordered_map<void(*)( limen::Object& ), size_t>& sleepers() {
		static limen::stl::unordered_map<void(*)( limen::Object& ), size_t> map;
		return map;
	}
	std::atomic<bool> graphInvalidated{false};
	std::mutex graphRebuildMutex;

	// called from main, render threads and async behaviors at once, these guard `cache`
	std::mutex controllerCacheMutex;
	std::mutex cameraCacheMutex;
}

limen::Entity& limen::Scene::getController() {
	if ( auto* camera = limen::editor::camera() ) return *camera;
	if ( auto* viewpoint = limen::viewpoint::current() ) return *viewpoint; // (a camera the player sees from: a waking body's eyes)
	return this->getPlayer();
}
limen::Entity& limen::Scene::getPlayer() {
	std::lock_guard<std::mutex> lock( controllerCacheMutex );
	auto& controllers = ::cache.controllers;
	if ( auto it = controllers.find(""); it != controllers.end() && limen::Entity::alive( it->second.first, it->second.second ) ) {
		return *(it->second.first);
	}

	auto controller = this->findByName("Player");
	limen::Entity* chosen = controller ? controller : this;
	controllers[""] = { chosen, chosen->uid() };
	return *chosen;
}
const limen::Entity& limen::Scene::getController() const {
	limen::Scene& scene = *const_cast<limen::Scene*>(this);
	return scene.getController();
}

pod::Camera& limen::Scene::getCamera( limen::Entity& controller ) {
	// camera is in the map, rewritten once a frame under this lock
	std::lock_guard<std::mutex> lock( cameraCacheMutex );
	auto uid = controller.uid();
	auto& cache = ::cache.cameras[uid];
	auto& cachedCamera = cache.camera;
	auto& lastFrame = cache.lastFrame;

	if ( lastFrame != limen::time::frame ) {
		auto& sourceCamera = controller.getComponent<pod::Camera>();
		auto& controllerName = controller.name();
		if ( controllerName == "Player" ) limen::camera::update( sourceCamera );
		// copy all matrices
		for ( auto i = 0; i < limen::camera::maxViews; ++i ) {
			limen::camera::view( cachedCamera, limen::camera::view( sourceCamera, i ), i );
			limen::camera::projection( cachedCamera, limen::camera::projection( sourceCamera, i ), i );
		}
		// flatten the transform in the event the parent transform updates later
		auto transform = limen::transform::flatten( sourceCamera.transform );
		cachedCamera.transform = transform;
		lastFrame = limen::time::frame;

		// the 3D sky, as its camera sees it
		if ( auto entity = limen::SkyCameraBehavior::of( *this ); entity && ( controllerName == "Player" || &controller == (limen::Entity*) limen::editor::camera() || &controller == limen::viewpoint::current() ) ) {
			const float scale = std::max( entity->getComponent<limen::SkyCameraBehavior::State>().scale, 0.001f );

			auto cameraTransform = entity->getComponent<pod::Transform<>>();
			cameraTransform.position += (transform.position / scale);
			cameraTransform.orientation = transform.orientation;

			pod::Camera skyCamera = sourceCamera;
			skyCamera.transform = cameraTransform;
			limen::camera::update( skyCamera );

			int auxOffset = 2;
			for ( auto i = 0; i < 2; ++i ) {
				if ( (i + auxOffset) < limen::camera::maxViews ) {
					limen::camera::view( cachedCamera, limen::camera::view( skyCamera, i ), i + auxOffset );
					limen::camera::projection( cachedCamera, limen::camera::projection( sourceCamera, i ), i + auxOffset );
				}
			}
		}
	}
	return cachedCamera;
}

// ick
const pod::Camera& limen::Scene::getCamera( const limen::Entity& controller ) const {
	limen::Scene& scene = const_cast<limen::Scene&>(*this);
	limen::Entity& entity = const_cast<limen::Entity&>(controller);
	return scene.getCamera( entity );
}

void limen::Scene::invalidateGraph() {
	graphInvalidated.store( true );
	{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); ::cache.controllers.clear(); }
	// not clear(): another thread may hold a cached camera, refresh each entry on next use
	{ std::lock_guard<std::mutex> lock( cameraCacheMutex ); for ( auto& pair : ::cache.cameras ) pair.second.lastFrame = ~(decltype(pair.second.lastFrame)) 0; }
}
limen::Scene::Graph limen::Scene::getGraph() {
	auto snapshot = graphCache.snapshot();
	if ( graphInvalidated.load() || snapshot->entities.empty() ) {
		// one thread rebuilds, the rest wait for it and then take what it published
		std::lock_guard<std::mutex> lock( graphRebuildMutex );
		snapshot = graphCache.snapshot();
		if ( graphInvalidated.exchange( false ) || snapshot->entities.empty() ) {
			{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); ::cache.controllers.clear(); }

			GraphCache next;

			this->process([&]( limen::Entity* entity ) {
				if ( !entity->hasComponent<limen::ObjectBehavior::State>() ) return;
				auto& eMetadata = entity->getComponent<limen::ObjectBehavior::State>();
				if ( eMetadata.system.ignoreGraph ) return;

				next.entities.emplace_back(entity);
				if ( !entity->getGraph().render.empty() ) next.render.emplace_back( (limen::Object*) entity );

				auto* self = (limen::Object*) entity;
				auto& behaviorGraph = entity->getGraph();
				// not queued per behaviour: concurrent ones on one entity raced (TSAN)
				auto sleepChannelsOf = [&]( GraphCache::Ticker& ticker ) {
					ticker.wake = self->wakeBlock();
					bool any = false;
					ticker.channels.assign( ticker.functions.size(), 0xff );
					for ( size_t i = 0; i < ticker.functions.size(); ++i ) {
						auto it = ::sleepers().find( ticker.functions[i] );
						if ( it != ::sleepers().end() ) { ticker.channels[i] = (uint8_t) it->second; any = true; }
					}
					if ( !any ) ticker.channels.clear();
				};
				GraphCache::Entry entry{ self->wakeBlock() };
				if ( !behaviorGraph.tick.serial.empty() ) { entry.serial = (int32_t) next.serial.size(); sleepChannelsOf( next.serial.emplace_back( GraphCache::Ticker{ self, behaviorGraph.tick.serial } ) ); }
				if ( !behaviorGraph.tick.parallel.empty() ) { entry.parallel = (int32_t) next.parallel.size(); sleepChannelsOf( next.parallel.emplace_back( GraphCache::Ticker{ self, behaviorGraph.tick.parallel } ) ); }
				if ( entry.serial >= 0 || entry.parallel >= 0 ) next.entries.emplace_back( entry );
			});

			// the renderer records again only when what renders by its behaviours came or went: an entity that draws nothing of itself (a muzzle
			// flash's light, a particle effect, a sound's source) made or let go every few frames by a turret's fire had every render mode wait for
			// the GPU and record again each time; what draws (a graph's objects, drawables, views, shadows) asks for it where it changes
			const bool renders = snapshot->entities.empty() || snapshot->render != next.render;
			next.generation = ++generations;
			graphCache.publish( std::move( next ) );
			snapshot = graphCache.snapshot();
			if ( renders ) limen::renderer::states::rebuild = true;
		}
	}
	return Graph( std::shared_ptr<const Graph::container_t>( snapshot, &snapshot->entities ) );
}

namespace {
	// after every entity's tick, each module on its scene components in order, under the registry lock from lightmaps to masks:
	// GI grid follows the eye; changed lightmaps before the draws that read them; animated textures' frames; touched draws when stale; drawables' places and ambient light;
	// the renderer scene; GI grid and movers when the draws were stale; masks; graphs woken to rebind a rebuilt array
	void lateTick( limen::Scene& scene ) {
	#if !LIMEN_ENV_DREAMCAST
		limen::gi::followEye( scene );
	#endif
		auto& resources = scene.getComponent<limen::graph::Resources>();
		auto& drawn = scene.getComponent<limen::graph::Drawn>();
		bool rebuild = false;
		{
			std::lock_guard<std::mutex> lock( *resources.mutex );
		#if !LIMEN_ENV_DREAMCAST
			if ( limen::graph::updateLightmaps( scene.getComponent<pod::LightLayers>(), resources ) > 0 ) limen::gi::fieldTouched();
		#else
			limen::graph::updateLightmaps( scene.getComponent<pod::LightLayers>(), resources );
		#endif
			const bool stale = drawn.stale;
			if ( limen::graph::animateTextures( scene.getComponent<limen::graph::TextureAnimations>(), resources, limen::time::simulation::current ) && !stale ) limen::graph::sendTextures( drawn, resources );
			if ( limen::graph::animateMaterials( scene.getComponent<limen::graph::MaterialAnimations>(), resources, limen::time::simulation::current ) && !stale ) limen::graph::sendMaterials( drawn, resources );
			if ( stale ) {
				LIMEN_PROFILE_ZONE("graph tick: draws");
				drawn.stale = false;
				limen::graph::sendDraws( drawn, resources );
			}
			limen::drawable::tick( &scene.getComponent<pod::AmbientProbes>(), &scene.getComponent<pod::ReflectionProbes>() );
			{ LIMEN_PROFILE_ZONE("graph tick: renderer scene");
			rebuild = limen::renderer::updateScene( drawn.scene, limen::scene::settings.rt.emitters ) || rebuild;
			}
		#if !LIMEN_ENV_DREAMCAST
			auto& grid = scene.getComponent<limen::gi::SceneGrid>();
			if ( stale ) {
				LIMEN_PROFILE_ZONE("graph tick: gi");
				grid.bounced = scene.getComponent<limen::graph::Scenery>().bounced;
				rebuild = limen::gi::upload( grid, drawn.scene ) || rebuild;
				static thread_local limen::stl::vector<uint32_t> rows, triangles;
				limen::renderer::dynamicRows( drawn.scene, rows, triangles );
				rebuild = limen::gi::dynamics( drawn.scene, rows, triangles ) || rebuild;
			}
			if ( limen::renderer::movedLastUpdate( drawn.scene ) ) limen::gi::dynamicTouched();
			rebuild = limen::gi::growLightMasks( grid, drawn.scene ) || rebuild;
			limen::gi::maskTick( grid, drawn.scene );
		#endif
			if ( rebuild ) limen::renderer::states::rebuild = true; // readers of a rebuilt array rebind it
		}
	}
}

limen::stl::vector<limen::Scene*> limen::scene::scenes;
bool limen::scene::printTaskCalls = false;

namespace {
	// the add-ons an export is read through that are off, and the common packs it reads that are not there, named; "" none
	limen::stl::string addonsOff( const limen::pack::Manifest& manifest ) {
		limen::stl::string off;
		for ( const auto& addon : manifest.addons ) if ( !limen::addon::enabled( addon ) ) off += ( off.empty() ? "" : ", " ) + addon;
		for ( const auto& addon : manifest.commons ) if ( !limen::pack::commonMounted( addon ) ) off += ( off.empty() ? "" : ", " ) + addon + "'s common pack";
		return off;
	}
}
limen::Scene& limen::scene::load( const limen::stl::string& name, const limen::stl::string& _filename, const limen::stl::string& _map ) {
	limen::property::loading();
	limen::Scene* scene = limen::instantiator::hasObject( name ) ? (limen::Scene*) &limen::instantiator::instantiate( name ) : new limen::Scene;
	limen::scene::scenes.emplace_back( scene );

	limen::stl::string filename = _filename;
	if ( _filename == "" ) filename = FMT_FORMAT("/{}/scene.json", limen::string::lowercase(name));
	// a scene's pack, the file named (where limen::pack::ofScene put it): its manifest's `scene` is read from it, its data/ layout mounted over data/
	// while loaded; its own files are where the scene's folder had them (`scene` names its file there), so they keep the paths, and IDs, they have
	// loaded from the folder; its unpacked folder the same
	std::shared_ptr<limen::pack::Reader> pack;
	limen::stl::string packFile, packFolder;
	limen::stl::vector<size_t> packed;
	if ( _filename == "" && limen::string::lowercase( limen::io::extension( name, -1 ) ) == LIMEN_PACK_EXTENSION ) {
		packFile = limen::io::normalize( name.find( "://" ) != limen::stl::string::npos ? name : "scene://" + name );
		pack = std::make_shared<limen::pack::Reader>();
		limen::pack::Manifest manifest;
		if ( pack->open( packFile ) ) limen::pack::manifestOf( packFile, manifest );
		const auto file = manifest.scene;
		const auto off = ::addonsOff( manifest );
		if ( file.empty() ) {
			LIMEN_MSG_ERROR( "{} is not a scene: {}", packFile, pack->why.empty() ? limen::stl::string( "its manifest names none" ) : pack->why );
			pack = NULL;
		} else if ( !off.empty() ) {
			LIMEN_MSG_ERROR( "{} is read through what is not here: {} (an add-on is turned on at the start menu; a common pack is in its add-on's folder)", packFile, off );
			pack = NULL;
			filename = ""; // (its scene.json, read through the pack by its path, is not read either)
		} else if ( file.find( "://" ) == limen::stl::string::npos ) {
			LIMEN_MSG_ERROR( "{} is a scene pack of an older form (its manifest does not name the scene's folder): export it again", packFile );
			pack = NULL;
		} else {
			for ( const auto& mounted : limen::pack::mountRoot( pack, 200 ) ) packed.emplace_back( mounted.hash );
			packFolder = limen::io::directory( file );
			packed.emplace_back( limen::vfs::mount( limen::pack::mount( packFolder, pack, "", 200 ) ).hash );
			filename = file;
		}
	} else if ( limen::pack::Manifest manifest; limen::pack::manifestOf( limen::io::directory( filename ), manifest ) && !manifest.scene.empty() && !::addonsOff( manifest ).empty() ) {
		LIMEN_MSG_ERROR( "{} is read through what is not here: {} (an add-on is turned on at the start menu; a common pack is in its add-on's folder)", filename, ::addonsOff( manifest ) );
		filename = "";
	} else if ( limen::pack::Manifest manifest; limen::pack::manifestOf( limen::io::directory( filename ), manifest ) && !manifest.scene.empty() ) {
		// an unpacked pack: its data/ layout mounted as the pack's would be, its root at the scene's folder as the pack's is
		const auto unpacked = limen::vfs::resolveBase( limen::io::directory( limen::io::locate( filename ) ) ); // (on disk)
		for ( const auto& mounted : limen::vfs::mountRoot( unpacked, 200 ) ) packed.emplace_back( mounted.hash );
		if ( manifest.scene.find( "://" ) != limen::stl::string::npos ) {
			limen::stl::string prefix, point;
			limen::io::splitUri( limen::io::directory( manifest.scene ), prefix, point );
			packed.emplace_back( limen::vfs::mount( limen::vfs::createDiskMount( prefix + unpacked, 200, point ) ).hash );
			filename = manifest.scene;
		}
	}
	// a template given its map: its description under one of the scene's own, the map its graph's asset, or a file that names the map imported over it
	limen::stl::string map;
	const auto* description = _map.empty() ? NULL : limen::description::load( limen::io::resolveURI( filename ) );
	if ( description ) {
		map = limen::io::resolveURI( _map, limen::io::directory( description->source ) );
		limen::description::Builder builder;
		if ( limen::asset::resolveToPayload( map ).type == limen::asset::Type::JSON ) builder.prefab( map );
		else builder.asset( map );
		builder.prefab( description );
		for ( const auto& message : builder.report().messages ) LIMEN_MSG_ERROR( "{} with {}: {}", filename, map, message );
		auto own = std::make_shared<limen::description::Description>( builder.build() );
		own->source = description->source; // its ID and folder: the template's
		scene->load( std::move( own ), {} );
	} else scene->load(filename);

	auto& metadata = scene->getComponent<limen::SceneBehavior::State>();
	metadata.map = map;
	auto& metadataObject = scene->getComponent<limen::ObjectBehavior::State>();
	if ( pack ) {
		// paths without a scheme read from the scene's folder, the pack
		packed.emplace_back( limen::vfs::mount( limen::pack::mount( "://", pack, "", 200 ) ).hash );
		metadata.mount.pack = packFile;
		metadata.mount.folder = packFolder;
		metadata.mount.packed = packed;
		metadata.mount.hash = 0;
	} else {
		auto mountUri = FMT_FORMAT("://{}", limen::vfs::resolveBase( metadataObject.system.root ) );
		auto mount = limen::vfs::mount( limen::vfs::createDiskMount( mountUri, 200 ) );
		metadata.mount.hash = mount.hash;
		metadata.mount.packed = packed;
	}

	scene->getComponent<limen::SceneBehavior::State>().name = name;

	scene->initialize();

	return *scene;
}
limen::Scene& limen::scene::load( const limen::stl::string& name, const ext::json::Value& data ) {
	limen::property::loading();
	limen::Scene* scene = limen::instantiator::hasObject( name ) ? (limen::Scene*) &limen::instantiator::instantiate( name ) : new limen::Scene;
	limen::scene::scenes.emplace_back( scene );
	if ( data != "" ) scene->load(data);

	scene->getComponent<limen::SceneBehavior::State>().name = name;
	scene->initialize();

	return *scene;
}
void limen::scene::unload() {
	limen::Scene* current = limen::scene::scenes.back();
	current->queueDeletion();
	limen::gui::clearShown(); // (its captions and hint are not the next one's)
	limen::io::forget( current->uid() ); // drops its entities' pending sends
	// its view stops drawing now and the renderer destroys it a frame later; the next scene creates its own
	if ( current->hasComponent<pod::SceneView>() ) {
		auto& view = current->getComponent<pod::SceneView>();
		limen::renderer::destroyView( view.id );
		view.id = 0;
	}
	limen::FeedBehavior::release( *current ); // (its cameras' views too)

	{
		auto& metadataScene = current->getComponent<limen::SceneBehavior::State>();
		if ( metadataScene.mount.hash ) limen::vfs::unmount( metadataScene.mount.hash );
		for ( auto hash : metadataScene.mount.packed ) limen::vfs::unmount( hash );
		metadataScene.mount.packed.clear();
	}
	
	// what it has of its graphs on the GPU
	if ( current->hasComponent<limen::graph::Drawn>() ) limen::graph::destroy( *current );
	// destroy physics state
	if ( current->hasComponent<limen::physics::World>() ) {
		limen::physics::terminate( *current );
	}

	limen::renderer::states::rebuild = true;
	limen::renderer::states::resized = true;
	
	limen::scene::scenes.pop_back();
}
limen::Scene& limen::scene::current() {
	if ( limen::scene::scenes.empty() ) {
		return limen::Entity::null.as<limen::Scene>();
	}

	return *limen::scene::scenes.back();
}
void limen::scene::registerSleeper( void (*tick)( limen::Object& ), size_t channel ) {
	::sleepers()[tick] = channel;
}
bool limen::scene::unregisterSleeper( void (*tick)( limen::Object& ) ) {
	return ::sleepers().erase( tick ) > 0;
}
void limen::scene::invalidateGraphs() {
	for ( auto scene : limen::scene::scenes ) {
		if ( !scene ) continue;
		scene->invalidateGraph();
	}
}

void limen::scene::tick() {
	if ( scenes.empty() ) return;

	auto& scene = limen::scene::current();
	auto graph = scene.getGraph();
	limen::profile::count( "entities in graph", graph.size() );
	
//	limen::physics::tick( scene );

	auto cache = graphCache.snapshot();
	// entities that may have a tick: sleepers are parked after their tick until wake()
	{
		LIMEN_PROFILE_ZONE("scene awake");
		limen::Component::wakeDue( limen::physics::time::current );
		if ( awakeFor != cache->generation ) {
			limen::stl::vector<const limen::Component::WakeToken*> tokens;
			tokens.reserve( cache->entries.size() );
			for ( auto& entry : cache->entries ) tokens.emplace_back( entry.wake );
			awake.reset( tokens );
			awakeFor = cache->generation;
			awake.park( [&]( size_t i ){ return cache->asleep( i ); } );
		} else awake.drain();
	}
	if ( limen::profile::enabled ) {
		size_t serial = 0, parallel = 0;
		for ( auto i : awake.entries() ) { serial += cache->entries[i].serial >= 0; parallel += cache->entries[i].parallel >= 0; }
		limen::profile::count( "entities awake: serial", serial );
		limen::profile::count( "entities awake: parallel", parallel );
	}
	// async behaviors: one task per worker pulling the next entity off a shared counter, so no per-entity task and it balances itself
	// the ring is waited for before the serial one, so with one worker (the Dreamcast has one) a task has nothing to run beside
	if ( !cache->parallel.empty() ) {
		const auto& awakeList = awake.entries();
		auto tickAsync = [&cache]( size_t index ) {
			const auto& entry = cache->entries[index];
			if ( entry.parallel < 0 ) return;
			auto& ticker = cache->parallel[entry.parallel];
			for ( size_t k = 0; k < ticker.functions.size(); ++k ) {
				if ( ticker.asleep( k ) ) continue;
				auto fun = ticker.functions[k];
				if ( limen::profile::enabled ) { auto start = limen::profile::now(); fun( *ticker.self ); limen::profile::behavior( (const void*) fun, limen::profile::now() - start ); } // `profile behaviors`
				else fun( *ticker.self );
			}
		};
		const size_t count = limen::thread::workers > 1 ? std::min<size_t>( limen::thread::workers, awakeList.size() ) : 0;
		if ( count == 0 ) {
			LIMEN_PROFILE_ZONE("scene async behaviors");
			for ( auto index : awakeList ) tickAsync( index );
		} else {
			std::atomic<size_t> next{0};
			auto tasks = limen::thread::schedule( true, false );
			for ( size_t i = 0; i < count; ++i ) tasks.queue([&next, &awakeList, &tickAsync]{
				LIMEN_PROFILE_ZONE("scene async behavior task");
				for ( size_t n = next.fetch_add( 1 ); n < awakeList.size(); n = next.fetch_add( 1 ) ) tickAsync( awakeList[n] );
			});
			// async behaviors (all workers) then serial ones on this thread, they used to overlap
			LIMEN_PROFILE_ZONE("scene async behaviors");
			auto workers = limen::thread::execute( tasks );
			limen::thread::wait( workers );
		}
	}
	awake.drain();
	{
		LIMEN_PROFILE_ZONE("scene serial behaviors");
		for ( auto index : awake.entries() ) {
			const auto& entry = cache->entries[index];
			if ( entry.serial < 0 ) continue;
			auto& ticker = cache->serial[entry.serial];
			for ( size_t i = 0; i < ticker.functions.size(); ++i ) {
				if ( ticker.asleep( i ) ) continue;
				auto fun = ticker.functions[i];
				if ( limen::profile::enabled ) { auto start = limen::profile::now(); fun( *ticker.self ); limen::profile::behavior( (const void*) fun, limen::profile::now() - start ); }
				else fun( *ticker.self );
			}
		}
	}
	{ LIMEN_PROFILE_ZONE("scene awake"); awake.park( [&]( size_t i ){ return cache->asleep( i ); } ); }
	// what its entities sent that is due, and what that sends that is due now
	if ( auto* io = limen::io::stateOf( scene.uid(), false ) ) { LIMEN_PROFILE_ZONE("io"); limen::io::tick( *io ); }
	// its instances' skeletons, all in one phase: what read their bones' entities this tick read last tick's, what draws them reads this tick's
	{ LIMEN_PROFILE_ZONE("graph: animation"); limen::animator::tick( scene, limen::physics::time::delta ); }
	{ LIMEN_PROFILE_ZONE("graph tick"); ::lateTick( scene ); }

	{ LIMEN_PROFILE_ZONE("debug draw"); limen::debug::draw( limen::time::delta ); }
	{ LIMEN_PROFILE_ZONE("world text"); limen::text::drawWorlds( limen::time::delta ); }
	{ LIMEN_PROFILE_ZONE("particles"); limen::particles::update( limen::time::delta ); }
	{ LIMEN_PROFILE_ZONE("effects"); limen::effect::draw( limen::time::delta ); }
	{ LIMEN_PROFILE_ZONE("gui flush"); limen::gui::flush(); }
}
void limen::scene::render() {
	if ( scenes.empty() ) return;
	auto& scene = limen::scene::current();
	auto graph = scene.getGraph();
	{ LIMEN_PROFILE_ZONE("scene render"); auto cache = graphCache.snapshot(); for ( auto entity : std::views::reverse( cache->render ) ) entity->render(); }
}
void limen::scene::destroy() {
	while ( !scenes.empty() ) unload();
}