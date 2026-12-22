#include <uf/engine/property/unclaimed.h>
#include <uf/engine/scene/view.h>
#include <uf/engine/scene/awake.h>
#include <uf/utils/time/time.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/scene/behavior.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/scene/settings.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/text/world.h>
#include <uf/engine/gui/gui.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/description/description.h>
#include <uf/engine/ext.h>
#include <uf/engine/editor/editor.h>
#include <uf/engine/io/io.h>
#include <uf/utils/memory/cow.h>
#include <uf/utils/debug/profile.h>
#include "../ext/sky/camera.h"

#include <mutex>
#include <ranges>

UF_OBJECT_REGISTER_BEGIN(uf::Scene)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::ObjectBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::SceneBehavior)
UF_OBJECT_REGISTER_END()
uf::Scene::Scene() UF_BEHAVIOR_ENTITY_CPP_ATTACH(uf::Scene)

namespace {
	// the player by name and each controller's camera as of its frame, invalidated with the graph; there is one scene at a time
	struct {
		uf::stl::unordered_map<uf::stl::string, std::pair<uf::Entity*, size_t>> controllers;
		uf::stl::unordered_map<size_t, pod::CachedCamera> cameras;
	} cache;

	// the entity list and the behaviours to tick on them, published together as one immutable snapshot
	struct GraphCache {
		// one entity's tick functions, taken from its behaviour graph; run in order
		struct Ticker {
			uf::Object* self;
			uf::stl::vector<pod::Behavior::function_t> functions;
			uf::stl::vector<uint8_t> channels;
			const uf::Component::WakeToken* wake = NULL;
			bool asleep( size_t i ) const { return wake->frozen || ( !channels.empty() && channels[i] != 0xff && wake->sleptAt[channels[i]] == wake->value.load( std::memory_order_seq_cst ) ); }
			bool allAsleep() const {
				if ( wake->frozen ) return true;
				if ( channels.empty() ) return false;
				for ( size_t i = 0; i < channels.size(); ++i ) if ( !asleep( i ) ) return false;
				return true;
			}
		};
		// an entity with something to tick: its ticker indices, -1 none, numbered in tick order; uf::scene::Awake indexes these
		struct Entry {
			const uf::Component::WakeToken* wake = NULL;
			int32_t serial = -1;
			int32_t parallel = -1;
		};

		uint64_t generation = 0;
		uf::stl::vector<uf::Entity*> entities;
		uf::stl::vector<Entry> entries;
		uf::stl::vector<Ticker> serial;
		uf::stl::vector<Ticker> parallel;
		// whether every tick of entry `i` is asleep, so the scheduler can park it
		bool asleep( size_t i ) const {
			const auto& entry = entries[i];
			return ( entry.serial < 0 || serial[entry.serial].allAsleep() ) && ( entry.parallel < 0 || parallel[entry.parallel].allAsleep() );
		}
		uf::stl::vector<uf::Object*> render;
	};
	uf::stl::cow<GraphCache> graphCache;
	// entities that may have a tick, for the list above; only the main thread's scene tick touches them
	uf::scene::Awake& awake = *new uf::scene::Awake;
	uint64_t awakeFor = 0;
	uint64_t generations = 0; // under graphRebuildMutex
	uf::stl::unordered_map<void(*)( uf::Object& ), size_t>& sleepers() {
		static uf::stl::unordered_map<void(*)( uf::Object& ), size_t> map;
		return map;
	}
	std::atomic<bool> graphInvalidated{false};
	std::mutex graphRebuildMutex;

	// called from main, render threads and async behaviors at once, these guard `cache`
	std::mutex controllerCacheMutex;
	std::mutex cameraCacheMutex;
}

uf::Entity& uf::Scene::getController() {
	if ( auto* camera = uf::editor::camera() ) return *camera;
	return this->getPlayer();
}
uf::Entity& uf::Scene::getPlayer() {
	std::lock_guard<std::mutex> lock( controllerCacheMutex );
	auto& controllers = ::cache.controllers;
	if ( auto it = controllers.find(""); it != controllers.end() && uf::Entity::alive( it->second.first, it->second.second ) ) {
		return *(it->second.first);
	}

	auto controller = this->findByName("Player");
	uf::Entity* chosen = controller ? controller : this;
	controllers[""] = { chosen, chosen->uid() };
	return *chosen;
}
const uf::Entity& uf::Scene::getController() const {
	uf::Scene& scene = *const_cast<uf::Scene*>(this);
	return scene.getController();
}

pod::Camera& uf::Scene::getCamera( uf::Entity& controller ) {
	// camera is in the map, rewritten once a frame under this lock
	std::lock_guard<std::mutex> lock( cameraCacheMutex );
	auto uid = controller.uid();
	auto& cache = ::cache.cameras[uid];
	auto& cachedCamera = cache.camera;
	auto& lastFrame = cache.lastFrame;

	if ( lastFrame != uf::time::frame ) {
		auto& sourceCamera = controller.getComponent<pod::Camera>();
		auto& controllerName = controller.name();
		if ( controllerName == "Player" ) uf::camera::update( sourceCamera );
		// copy all matrices
		for ( auto i = 0; i < uf::camera::maxViews; ++i ) {
			uf::camera::view( cachedCamera, uf::camera::view( sourceCamera, i ), i );
			uf::camera::projection( cachedCamera, uf::camera::projection( sourceCamera, i ), i );
		}
		// flatten the transform in the event the parent transform updates later
		auto transform = uf::transform::flatten( sourceCamera.transform );
		cachedCamera.transform = transform;
		lastFrame = uf::time::frame;

		// the 3D sky, as its camera sees it
		if ( auto entity = ext::SkyCameraBehavior::of( *this ); entity && ( controllerName == "Player" || &controller == (uf::Entity*) uf::editor::camera() ) ) {
			const float scale = std::max( entity->getComponent<ext::SkyCameraBehavior::Metadata>().scale, 0.001f );

			auto cameraTransform = entity->getComponent<pod::Transform<>>();
			cameraTransform.position += (transform.position / scale);
			cameraTransform.orientation = transform.orientation;

			pod::Camera skyCamera = sourceCamera;
			skyCamera.transform = cameraTransform;
			uf::camera::update( skyCamera );

			int auxOffset = 2;
			for ( auto i = 0; i < 2; ++i ) {
				if ( (i + auxOffset) < uf::camera::maxViews ) {
					uf::camera::view( cachedCamera, uf::camera::view( skyCamera, i ), i + auxOffset );
					uf::camera::projection( cachedCamera, uf::camera::projection( sourceCamera, i ), i + auxOffset );
				}
			}
		}
	}
	return cachedCamera;
}

// ick
const pod::Camera& uf::Scene::getCamera( const uf::Entity& controller ) const {
	uf::Scene& scene = const_cast<uf::Scene&>(*this);
	uf::Entity& entity = const_cast<uf::Entity&>(controller);
	return scene.getCamera( entity );
}

void uf::Scene::invalidateGraph() {
	graphInvalidated.store( true );
	{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); ::cache.controllers.clear(); }
	// not clear(): another thread may hold a cached camera, refresh each entry on next use
	{ std::lock_guard<std::mutex> lock( cameraCacheMutex ); for ( auto& pair : ::cache.cameras ) pair.second.lastFrame = ~(decltype(pair.second.lastFrame)) 0; }
}
uf::Scene::Graph uf::Scene::getGraph() {
	auto snapshot = graphCache.snapshot();
	if ( graphInvalidated.load() || snapshot->entities.empty() ) {
		// one thread rebuilds, the rest wait for it and then take what it published
		std::lock_guard<std::mutex> lock( graphRebuildMutex );
		snapshot = graphCache.snapshot();
		if ( graphInvalidated.exchange( false ) || snapshot->entities.empty() ) {
			{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); ::cache.controllers.clear(); }

			GraphCache next;

			this->process([&]( uf::Entity* entity ) {
				if ( !entity->hasComponent<uf::ObjectBehavior::Metadata>() ) return;
				auto& eMetadata = entity->getComponent<uf::ObjectBehavior::Metadata>();
				if ( eMetadata.system.ignoreGraph ) return;

				next.entities.emplace_back(entity);
				if ( !entity->getGraph().render.empty() ) next.render.emplace_back( (uf::Object*) entity );

				auto* self = (uf::Object*) entity;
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

			next.generation = ++generations;
			graphCache.publish( std::move( next ) );
			snapshot = graphCache.snapshot();
			uf::renderer::states::rebuild = true;
		}
	}
	return Graph( std::shared_ptr<const Graph::container_t>( snapshot, &snapshot->entities ) );
}

namespace {
	// after every entity's tick, each module on its scene components in order, under the registry lock from lightmaps to masks:
	// GI grid follows the eye; changed lightmaps before the draws that read them; touched draws when stale; drawables' places and ambient light;
	// the renderer scene; GI grid and movers when the draws were stale; masks; graphs woken to rebind a rebuilt array
	void lateTick( uf::Scene& scene ) {
	#if !UF_ENV_DREAMCAST
		uf::gi::followEye( scene );
	#endif
		auto& resources = scene.getComponent<uf::graph::Resources>();
		auto& drawn = scene.getComponent<uf::graph::Drawn>();
		bool rebuild = false;
		{
			std::lock_guard<std::mutex> lock( *resources.mutex );
		#if !UF_ENV_DREAMCAST
			if ( uf::graph::updateLightmaps( scene.getComponent<pod::LightLayers>(), resources ) > 0 ) uf::gi::fieldTouched();
		#else
			uf::graph::updateLightmaps( scene.getComponent<pod::LightLayers>(), resources );
		#endif
			const bool stale = drawn.stale;
			if ( stale ) {
				UF_PROFILE_ZONE("graph tick: draws");
				drawn.stale = false;
				uf::graph::sendDraws( drawn, resources );
			}
			uf::drawable::tick( &scene.getComponent<pod::AmbientProbes>() );
			{ UF_PROFILE_ZONE("graph tick: renderer scene");
			rebuild = uf::renderer::updateScene( drawn.scene, uf::scene::settings.rt.emitters ) || rebuild;
			}
		#if !UF_ENV_DREAMCAST
			auto& grid = scene.getComponent<uf::gi::SceneGrid>();
			if ( stale ) {
				UF_PROFILE_ZONE("graph tick: gi");
				rebuild = uf::gi::upload( grid, drawn.scene ) || rebuild;
				static thread_local uf::stl::vector<uint32_t> rows, triangles;
				uf::renderer::dynamicRows( drawn.scene, rows, triangles );
				rebuild = uf::gi::dynamics( drawn.scene, rows, triangles ) || rebuild;
			}
			if ( uf::renderer::movedLastUpdate( drawn.scene ) ) uf::gi::dynamicTouched();
			rebuild = uf::gi::growLightMasks( grid, drawn.scene ) || rebuild;
			uf::gi::maskTick( grid, drawn.scene );
		#endif
			if ( rebuild ) uf::renderer::states::rebuild = true; // readers of a rebuilt array rebind it
		}
	}
}

uf::stl::vector<uf::Scene*> uf::scene::scenes;
bool uf::scene::printTaskCalls = false;

uf::Scene& uf::scene::load( const uf::stl::string& name, const uf::stl::string& _filename, const uf::stl::string& _map ) {
	uf::property::loading();
	uf::Scene* scene = uf::instantiator::hasObject( name ) ? (uf::Scene*) &uf::instantiator::instantiate( name ) : new uf::Scene;
	uf::scene::scenes.emplace_back( scene );

	uf::stl::string filename = _filename;
	if ( _filename == "" ) filename = FMT_FORMAT("/{}/scene.json", uf::string::lowercase(name));
	// a scene's pack, the file named (where uf::pack::ofScene put it): its manifest's `scene` is read from it, its data/ layout mounted over data/
	// while loaded; its own files are where the scene's folder had them (`scene` names its file there), so they keep the paths, and IDs, they have
	// loaded from the folder; its unpacked folder the same
	std::shared_ptr<uf::pack::Reader> pack;
	uf::stl::string packFile, packFolder;
	uf::stl::vector<size_t> packed;
	if ( _filename == "" && uf::string::lowercase( uf::io::extension( name, -1 ) ) == "pack" ) {
		packFile = uf::io::normalize( name.find( "://" ) != uf::stl::string::npos ? name : "scene://" + name );
		pack = std::make_shared<uf::pack::Reader>();
		uf::pack::Manifest manifest;
		if ( pack->open( packFile ) ) uf::pack::manifestOf( packFile, manifest );
		const auto file = manifest.scene;
		if ( file.empty() ) {
			UF_MSG_ERROR( "{} is not a scene: {}", packFile, pack->why.empty() ? uf::stl::string( "its manifest names none" ) : pack->why );
			pack = NULL;
		} else if ( file.find( "://" ) == uf::stl::string::npos ) {
			UF_MSG_ERROR( "{} is a scene pack of an older form (its manifest does not name the scene's folder): export it again", packFile );
			pack = NULL;
		} else {
			for ( const auto& mounted : uf::pack::mountRoot( pack, 200 ) ) packed.emplace_back( mounted.hash );
			packFolder = uf::io::directory( file );
			packed.emplace_back( uf::vfs::mount( uf::pack::mount( packFolder, pack, "", 200 ) ).hash );
			filename = file;
		}
	} else if ( uf::pack::Manifest manifest; uf::pack::manifestOf( uf::io::directory( filename ), manifest ) && !manifest.scene.empty() ) {
		// an unpacked pack: its data/ layout mounted as the pack's would be, its root at the scene's folder as the pack's is
		const auto unpacked = uf::vfs::resolveBase( uf::io::directory( uf::io::locate( filename ) ) ); // (on disk)
		for ( const auto& mounted : uf::vfs::mountRoot( unpacked, 200 ) ) packed.emplace_back( mounted.hash );
		if ( manifest.scene.find( "://" ) != uf::stl::string::npos ) {
			uf::stl::string prefix, point;
			uf::io::splitUri( uf::io::directory( manifest.scene ), prefix, point );
			packed.emplace_back( uf::vfs::mount( uf::vfs::createDiskMount( prefix + unpacked, 200, point ) ).hash );
			filename = manifest.scene;
		}
	}
	// a template given its map: its description under one of the scene's own, the map its graph's asset, or a file that names the map imported over it
	uf::stl::string map;
	const auto* description = _map.empty() ? NULL : uf::description::load( uf::io::resolveURI( filename ) );
	if ( description ) {
		map = uf::io::resolveURI( _map, uf::io::directory( description->source ) );
		uf::description::Builder builder;
		if ( uf::asset::resolveToPayload( map ).type == uf::asset::Type::JSON ) builder.prefab( map );
		else builder.asset( map );
		builder.prefab( description );
		for ( const auto& message : builder.report().messages ) UF_MSG_ERROR( "{} with {}: {}", filename, map, message );
		auto own = std::make_shared<uf::description::Description>( builder.build() );
		own->source = description->source; // its ID and folder: the template's
		scene->load( std::move( own ), {} );
	} else scene->load(filename);

	auto& metadata = scene->getComponent<uf::SceneBehavior::Metadata>();
	metadata.map = map;
	auto& metadataObject = scene->getComponent<uf::ObjectBehavior::Metadata>();
	if ( pack ) {
		// paths without a scheme read from the scene's folder, the pack
		packed.emplace_back( uf::vfs::mount( uf::pack::mount( "://", pack, "", 200 ) ).hash );
		metadata.mount.pack = packFile;
		metadata.mount.folder = packFolder;
		metadata.mount.packed = packed;
		metadata.mount.hash = 0;
	} else {
		auto mountUri = FMT_FORMAT("://{}", uf::vfs::resolveBase( metadataObject.system.root ) );
		auto mount = uf::vfs::mount( uf::vfs::createDiskMount( mountUri, 200 ) );
		metadata.mount.hash = mount.hash;
		metadata.mount.packed = packed;
	}

	scene->getComponent<uf::SceneBehavior::Metadata>().name = name;

	scene->initialize();

	return *scene;
}
uf::Scene& uf::scene::load( const uf::stl::string& name, const uf::Serializer& data ) {
	uf::property::loading();
	uf::Scene* scene = uf::instantiator::hasObject( name ) ? (uf::Scene*) &uf::instantiator::instantiate( name ) : new uf::Scene;
	uf::scene::scenes.emplace_back( scene );
	if ( data != "" ) scene->load(data);

	scene->getComponent<uf::SceneBehavior::Metadata>().name = name;
	scene->initialize();

	return *scene;
}
void uf::scene::unload() {
	uf::Scene* current = uf::scene::scenes.back();
	current->queueDeletion();
	uf::io::forget( current->uid() ); // drops its entities' pending sends
	// its view stops drawing now and the renderer destroys it a frame later; the next scene creates its own
	if ( current->hasComponent<pod::SceneView>() ) {
		auto& view = current->getComponent<pod::SceneView>();
		uf::renderer::destroyView( view.id );
		view.id = 0;
	}

	{
		auto& metadataScene = current->getComponent<uf::SceneBehavior::Metadata>();
		if ( metadataScene.mount.hash ) uf::vfs::unmount( metadataScene.mount.hash );
		for ( auto hash : metadataScene.mount.packed ) uf::vfs::unmount( hash );
		metadataScene.mount.packed.clear();
	}
	
	// what it has of its graphs on the GPU
	if ( current->hasComponent<uf::graph::Drawn>() ) uf::graph::destroy( *current );
	// destroy physics state
	if ( current->hasComponent<uf::physics::World>() ) {
		uf::physics::terminate( *current );
	}

	uf::renderer::states::rebuild = true;
	uf::renderer::states::resized = true;
	
	uf::scene::scenes.pop_back();
}
uf::Scene& uf::scene::current() {
	if ( uf::scene::scenes.empty() ) {
		return uf::Entity::null.as<uf::Scene>();
	}

	return *uf::scene::scenes.back();
}
void uf::scene::registerSleeper( void (*tick)( uf::Object& ), size_t channel ) {
	::sleepers()[tick] = channel;
}
void uf::scene::invalidateGraphs() {
	for ( auto scene : uf::scene::scenes ) {
		if ( !scene ) continue;
		scene->invalidateGraph();
	}
}

void uf::scene::tick() {
	if ( scenes.empty() ) return;

	auto& scene = uf::scene::current();
	auto graph = scene.getGraph();
	uf::profile::count( "entities in graph", graph.size() );
	
//	uf::physics::tick( scene );

	auto cache = graphCache.snapshot();
	// entities that may have a tick: sleepers are parked after their tick until wake()
	{
		UF_PROFILE_ZONE("scene awake");
		uf::Component::wakeDue( uf::physics::time::current );
		if ( awakeFor != cache->generation ) {
			uf::stl::vector<const uf::Component::WakeToken*> tokens;
			tokens.reserve( cache->entries.size() );
			for ( auto& entry : cache->entries ) tokens.emplace_back( entry.wake );
			awake.reset( tokens );
			awakeFor = cache->generation;
			awake.park( [&]( size_t i ){ return cache->asleep( i ); } );
		} else awake.drain();
	}
	if ( uf::profile::enabled ) {
		size_t serial = 0, parallel = 0;
		for ( auto i : awake.entries() ) { serial += cache->entries[i].serial >= 0; parallel += cache->entries[i].parallel >= 0; }
		uf::profile::count( "entities awake: serial", serial );
		uf::profile::count( "entities awake: parallel", parallel );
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
				if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); } // `profile behaviors`
				else fun( *ticker.self );
			}
		};
		const size_t count = uf::thread::workers > 1 ? std::min<size_t>( uf::thread::workers, awakeList.size() ) : 0;
		if ( count == 0 ) {
			UF_PROFILE_ZONE("scene async behaviors");
			for ( auto index : awakeList ) tickAsync( index );
		} else {
			std::atomic<size_t> next{0};
			auto tasks = uf::thread::schedule( true, false );
			for ( size_t i = 0; i < count; ++i ) tasks.queue([&next, &awakeList, &tickAsync]{
				UF_PROFILE_ZONE("scene async behavior task");
				for ( size_t n = next.fetch_add( 1 ); n < awakeList.size(); n = next.fetch_add( 1 ) ) tickAsync( awakeList[n] );
			});
			// async behaviors (all workers) then serial ones on this thread, they used to overlap
			UF_PROFILE_ZONE("scene async behaviors");
			auto workers = uf::thread::execute( tasks );
			uf::thread::wait( workers );
		}
	}
	awake.drain();
	{
		UF_PROFILE_ZONE("scene serial behaviors");
		for ( auto index : awake.entries() ) {
			const auto& entry = cache->entries[index];
			if ( entry.serial < 0 ) continue;
			auto& ticker = cache->serial[entry.serial];
			for ( size_t i = 0; i < ticker.functions.size(); ++i ) {
				if ( ticker.asleep( i ) ) continue;
				auto fun = ticker.functions[i];
				if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); }
				else fun( *ticker.self );
			}
		}
	}
	{ UF_PROFILE_ZONE("scene awake"); awake.park( [&]( size_t i ){ return cache->asleep( i ); } ); }
	// what its entities sent that is due, and what that sends that is due now
	if ( auto* io = uf::io::stateOf( scene.uid(), false ) ) { UF_PROFILE_ZONE("io"); uf::io::tick( *io ); }
	// its instances' skeletons, all in one phase: what read their bones' entities this tick read last tick's, what draws them reads this tick's
	{ UF_PROFILE_ZONE("graph: animation"); uf::animator::tick( scene, uf::physics::time::delta ); }
	{ UF_PROFILE_ZONE("graph tick"); ::lateTick( scene ); }

	uf::debug::draw( uf::time::delta );
	uf::text::drawWorlds( uf::time::delta );
	{ UF_PROFILE_ZONE("gui flush"); uf::gui::flush(); }
}
void uf::scene::render() {
	if ( scenes.empty() ) return;
	auto& scene = uf::scene::current();
	auto graph = scene.getGraph();
	{ UF_PROFILE_ZONE("scene render"); auto cache = graphCache.snapshot(); for ( auto entity : std::views::reverse( cache->render ) ) entity->render(); }
}
void uf::scene::destroy() {
	while ( !scenes.empty() ) unload();
}