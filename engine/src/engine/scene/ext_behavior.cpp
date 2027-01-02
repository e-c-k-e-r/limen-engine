#include <limen/engine/portal/views.h>
#include <limen/utils/renderer/scene.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/view.h>
#include "ext_behavior.h"
#include <optional>
#include <chrono>

#include <limen/utils/time/time.h>
#include <limen/engine/gi/static.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/transform.h>

#include <limen/utils/audio/audio.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>

#include <limen/engine/asset/asset.h>
#include <limen/engine/asset/masterdata.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include "../feed/behavior.h"

#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/inputs.h>


#include <limen/utils/window/payloads.h>

#include <limen/ext/ext.h>
#include <limen/ext/openvr/openvr.h>

#include <limen/engine/light/behavior.h>
#include "../audio/emitter/behavior.h"
#include "../sky/camera.h"

#include <limen/engine/ext.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/scene/settings.h>
#include <limen/engine/editor/editor.h>
#include <limen/engine/io/io.h>
#include <limen/engine/property/unclaimed.h>
#include <limen/engine/gui/panel.h>
#include "../region/world/behavior.h"

//#include "../../ext.h"
// #include "../../gui/gui.h"

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ExtSceneBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ExtSceneBehavior, ticks = true, renders = false, thread = "") // hangs on initialization
#define this ((limen::Scene*) &self)

namespace {
	limen::ExtSceneBehavior::State& lights();
	const limen::property::Table& lightsTable();
}
namespace {
	limen::stl::vector<pod::Component::userdata_t> detachedAudios;
	// last cursor-visibility we broadcast; hooks are state-change signals, not per-frame pulses
	bool lastCursorVisible = false;

	// a sky box's faces, as its file name's %d names them
	const char* const FACES[6] = { "front", "back", "up", "down", "right", "left" };
	// the files a sky box's name names: one per face
	void facesOf( const void* field, const limen::property::Found& found ) { for ( const char* face : ::FACES ) found( limen::string::replace( *(const limen::stl::string*) field, "%d", face ) ); }
	// faces front, back, up, down, right, left are the cube's +x -x +y -y +z -z, flipped and stacked vertically into one image
	void skyBox( limen::Object& self, limen::ExtSceneBehavior::State& metadata ) {
		if ( !limen::scene::settings.sky ) return;
		if ( this->hasComponent<pod::SceneView>() && this->getComponent<pod::SceneView>().id ) {
			auto& view = this->getComponent<pod::SceneView>();
			pod::Image::container_t pixels;
			pod::Vector2ui size = { 0, 0 };
			size_t format = 0, bpp = 8, channels = 4;
			bool whole = true;
			for ( auto name : ::FACES ) {
				// via the asset system: the PC writes a cache:// dtex as it reads a face, and the Dreamcast's resolveURI prefers that dtex
				const auto filename = this->resolveURI( limen::string::replace( metadata.sky.box.filename, "%d", name ) );
				limen::stl::string uri = filename;
				if ( !limen::asset::has( uri ) ) { auto payload = limen::asset::resolveToPayload( filename, "" ); uri = limen::asset::load( payload ); }
				if ( uri.empty() ) { whole = false; break; }
				pod::Image image = limen::asset::get<pod::Image>( uri );
				limen::asset::remove( uri );
				const bool packed = limen::renderer::enums::Format::PVR_ARGB1555_TWID <= image.format && image.format <= limen::renderer::enums::Format::PVR_ARGB4444_VQ_MIPMAP; // twiddled or compressed: left as is
				if ( !packed ) limen::image::flip( image );
				if ( size.x == 0 && size.y == 0 ) { size = image.size; format = image.format; if ( packed ) { channels = std::max<size_t>( 1, image.channels ); bpp = image.bpp / channels; } }
				else if ( size != image.size || format != image.format ) { LIMEN_MSG_WARNING( "the sky box's faces are not all one size and kind: {}", metadata.sky.box.filename ); whole = false; break; }
				const auto& p = image.pixels;
				pixels.insert( pixels.end(), p.begin(), p.end() );
			}
			if ( whole && size.x > 0 && size.y > 0 ) {
				pod::Image cube;
				limen::image::load( cube, pixels, { size.x, size.y * 6 }, bpp, channels );
				if ( limen::renderer::enums::Format::PVR_ARGB1555_TWID <= format && format <= limen::renderer::enums::Format::PVR_ARGB4444_VQ_MIPMAP ) cube.format = format;
				limen::renderer::TextureDesc desc;
				desc.kind = limen::renderer::TextureKind::CUBE;
				desc.layers = 6;
				view.sky = limen::renderer::createTexture( cube, desc );
				limen::renderer::setSky( view.id, view.sky );
			}
		}
	}
}

void limen::ExtSceneBehavior::initialize( limen::Object& self ) {
//	auto& assetLoader = this->getComponent<limen::asset>();
	auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();

	this->addHook( "system:Quit.%UID%", [&](){
		limen::renderer::settings::experimental::dedicatedThread = false;
		limen::ready = false;
	});

	this->addHook( "menu:Open", [&](pod::payloads::menuOpen& payload){
		// once per two seconds per menu, so a held key does not reopen it
		static limen::stl::unordered_map<limen::stl::string, double> opened;
		const double now = limen::time::current;
		auto at = opened.find( payload.name );
		if ( at == opened.end() || now - at->second >= 2.0 ) {
			opened[payload.name] = now;
			limen::stl::string key = payload.name;
			const auto file = metadata.menus.find( key );
			limen::Object& gui = this->loadChild( file != metadata.menus.end() ? file->second : "/gui/" + key + "/main.json", false );
			// what the payload gives the menu, layered over its file as its keys: a dialogue's line
			ext::json::Value keys;
			limen::property::save( limen::property::under( pod::payloads::menuOpen::properties(), "metadata", "menu" ), &payload, keys );
			if ( ext::json::isObject( keys ) && !keys.empty() ) if ( auto* origin = limen::description::originOf( gui ) ) {
				auto layer = limen::description::fromKeys( keys, true );
				origin->over.emplace_back( layer.get() );
				origin->own.emplace_back( std::move( layer ) );
			}
			gui.initialize();

			// an example to synthesize and playback speech
		/*
			pod::payloads::speech payload;
			payload.text = "Opening menu.";
			payload.callback = FMT_FORMAT( "sound:Emit.{}", this->uid() );
			limen::hook::call("llm:VALL-E.synthesize", payload);
		*/
		};
	});

	// renderer restart: the view and sky box are lost with it and recreated with the next
	this->addHook( "renderer:Lost", [&](){
		if ( !this->hasComponent<pod::SceneView>() ) return;
		auto& view = this->getComponent<pod::SceneView>();
		view.lost = view.id != 0;
		view.id = 0; view.sky = 0;
		limen::FeedBehavior::lost();
	});
	this->addHook( "renderer:Gained", [&](){
		if ( !this->hasComponent<pod::SceneView>() || !this->getComponent<pod::SceneView>().lost ) return;
		this->getComponent<pod::SceneView>().lost = false;
		this->callHook( "engine:Init3D.%UID%" );
		::skyBox( self, metadata );
	});
	this->addHook( "engine:Init3D.%UID%", [&](){
		// render mode, upscaler scale, VR eyes and post passes are the backend's
		auto& view = this->getComponent<pod::SceneView>();
		if ( !view.id ) {
			limen::renderer::ViewDesc desc;
			desc.noise = metadata.noise; desc.post = metadata.post; desc.pvr = metadata.pvr;
			view.id = limen::renderer::createView( desc );
		}
		limen::renderer::states::rebuild = true;
	});


	// over the settings' engine.scenes.lights and .rt defaults
	limen::description::load( self, limen::graph::Exporter::properties(), &metadata.exporter );
	limen::property::copy( ::lightsTable(), &metadata, &::lights() );
	metadata.rt = limen::scene::settings.rt;
	limen::description::load( self, metadata );
	metadata.light.max = std::min<uint32_t>( metadata.light.max, 256u ); // TILE_LIGHTS_MAX of common/lighttiles.slangh: lights past it go unlit
	// a volume the user set is not overridden by the scene
	for ( const auto& [ key, volume ] : metadata.volumes ) {
		if ( limen::settings::changed( "engine.audio.volumes." + key ) ) continue;
	#if LIMEN_AUDIO_MAPPED_VOLUMES
		limen::audio::volumes[key] = volume;
	#else
		if ( key == "bgm" ) limen::audio::volumes::bgm = volume;
		else if ( key == "sfx" ) limen::audio::volumes::sfx = volume;
		else if ( key == "voice" ) limen::audio::volumes::voice = volume;
	#endif
	}
	if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) metadata.shader.parameters[metadata.shader.time] = limen::physics::time::current;
	// render scale; an upscaler's preset over it is the backend's
	if ( self.hasComponent<pod::SceneView>() && self.getComponent<pod::SceneView>().id ) limen::renderer::setScale( self.getComponent<pod::SceneView>().id, metadata.framebuffer.scale );

	if ( metadata.shader.init3D ) this->callHook("engine:Init3D.%UID%");

	// lock control
	{
		pod::payloads::windowMouseCursorVisibility payload;
		payload.mouse.visible = false;
		::lastCursorVisible = false;
		limen::hook::call("window:Mouse.CursorVisibility", payload);
		limen::hook::call("window:Mouse.Lock");
	}

	::skyBox( self, metadata );

	// description keys nothing claimed, collected in dev builds once started, reported per engine.debug.properties.unclaimed;
	// their JSON footprint per engine.debug.properties.heap
	limen::io::atStart( self, []( limen::Entity& scene ) { limen::property::reportUnclaimed( scene ); } );
}
namespace {
	// tick's parts
	void accumulateFrames( limen::ExtSceneBehavior::State& metadata ) {
		++metadata.shader.frameAccumulate;
		if ( !metadata.shader.frameAccumulateReset && metadata.shader.frameAccumulateLimit && metadata.shader.frameAccumulate > metadata.shader.frameAccumulateLimit ) {
			metadata.shader.frameAccumulateReset = true;
		}
		if ( metadata.shader.frameAccumulateReset ) {
			metadata.shader.frameAccumulate = 0;
			metadata.shader.frameAccumulateReset = false;
		}
	}

	void playLagSound( limen::Object& self ) {
		static bool lagged = false;
		/* funi sound */ if ( lagged || limen::time::current - limen::time::previous > 5 ) {
			lagged = true;
			auto& controller = this->getController().as<limen::Object>();
			if ( controller.uid() != this->uid() ) {
				lagged = false;
				limen::AudioEmitterBehavior::Emit payload;
				payload.filename = "/ui/pl_drown1.ogg";
				payload.volume.mix = "sfx";
				payload.spatial = 1;
				controller.queueHook("sound:Emit.%UID%", payload);
			}
		}
	}

	void printWorldTree() {
		TIMER(1, limen::inputs::kbm::states::U || limen::scene::printTaskCalls )
		{
			for ( limen::Scene* scene : limen::scene::scenes ) {
				if ( !scene ) continue;
				limen::io::log( "Scene", __FILE__, __FUNCTION__, __LINE__, FMT_FORMAT("Scene: {}", limen::string::toString( *scene )) );
				scene->process([]( limen::Entity* entity, int depth ) {
					limen::stl::string indent = ""; for ( auto i = 1; i < depth; ++i ) indent += "\t";
					limen::stl::string location = "";

					if ( entity->hasComponent<pod::Transform<>>() ) {
						pod::Transform<> t = limen::transform::flatten(entity->getComponent<pod::Transform<>>());
						location = limen::string::toString( t.position ) + " " + limen::string::toString( t.orientation );
					}

					limen::io::log( "Scene", __FILE__, __FUNCTION__, __LINE__, FMT_FORMAT("{} {} {}", indent, limen::string::toString( *entity ), location ) );
				}, 1);
			}
		}
	}

	void takeScreenshot() {
		TIMER(1, limen::inputs::kbm::states::F11 ) {
			auto image = limen::renderer::screenshot( limen::renderer::Capture::SWAPCHAIN );
			if ( image.pixels.empty() ) return;

			std::time_t t = std::time(nullptr);
			const limen::stl::string filename = "user://screenshots/" + limen::string::time( "%Y-%m-%d_%H-%M-%S", t ) + ".png";
			limen::image::save( image, filename );
			LIMEN_MSG_DEBUG_IN(Render, "Screenshot saved to {}", filename);
		}
	}

#if LIMEN_USE_OPENAL
	void updateSoundListener( limen::Object& self ) {
			auto& controller = this->getController();
			// copy
			pod::Transform<> transform = controller.getComponent<pod::Transform<>>();
			if ( controller.hasComponent<pod::Camera>() ) {
				auto& camera = controller.getComponent<pod::Camera>();
				transform = camera.transform;
			/*
				transform.position += camera.transform.position;
				transform = limen::transform::reorient( transform );
			*/
			}
			transform = limen::transform::flatten( transform );		
			limen::audio::listener( transform );
	}
#endif

	// the player out of control while a modal Gui (or the editor) is up and in control again as it goes, by the cursor shown or hidden: the
	// Dreamcast's too, its window's cursor a maple mouse's (a pause there otherwise never ended)
	void regainControl( limen::Object& self ) {
			// change-driven, like the real window backends broadcast focus/resize:
			// only announce when the desired visibility actually flips, not every frame
			pod::payloads::windowMouseCursorVisibility payload;
			payload.mouse.visible = limen::gui::modal() || limen::editor::editing() || limen::editor::context();
			if ( payload.mouse.visible != ::lastCursorVisible ) {
				::lastCursorVisible = payload.mouse.visible;
				if ( !payload.mouse.visible ) limen::hook::call("window:Mouse.Lock");
				limen::hook::call("window:Mouse.CursorVisibility", payload);
			}
	}

	// the graph's images by kind, in material texture index order, plus the map's sky among the cubes, -1: the view's
	void feedImages( limen::Object& self ) {
		if ( !this->hasComponent<pod::SceneView>() || !this->getComponent<pod::SceneView>().id ) return;
		limen::graph::sendImages( limen::graph::ofCurrentScene<limen::graph::Drawn>(), limen::graph::ofCurrentScene<limen::graph::Resources>(), limen::graph::ofCurrentScene<limen::graph::Scenery>(), &limen::graph::ofCurrentScene<limen::graph::ImageFeeds>() );
	}

	struct SceneLight {
		limen::Entity* entity = NULL;
		pod::Vector3f position = {0,0,0};
		float range = 0.0f;
		pod::Vector3f color = {0,0,0};
		float intensity = 0.0f;
		float distance = 0;
		float bias = 0;
		int32_t type = 0;
		bool shadows = false;
		bool global = false;
		// a spot's world space direction and cone cosines, -1: no cone
		pod::Vector3f direction = {0,0,1};
		float cosOuter = -1.0f;
		float cosInner = -1.0f;
		float exponent = 1.0f;
		float lobe = 0.0f; // pod::Light::lobe
		pod::Vector3f across = {0,0,0}, along = {0,0,0}; // an area light's half sides, pod::Light::across
		float recess = 0.0f, glow = 0.0f; // pod::Light::recess, ::glow
		float wall = 0.0f, wallEdge = 0.0f, wallHeight = 0.0f; // pod::Light::wall, ::wallEdge, ::wallHeight
		float spread = 0.0f; // a sun's, radians
		float attenuation[3] = { 0.0f, 0.0f, 0.0f }; // Source's point or spot falloff
		bool map = false; // has a shadow map; `shadows`: read this frame
		bool casts = false; // shadows a renderer without maps draws its own way, pod::Light::CASTS
		bool due = false; // map drawn this frame
	};
	struct SceneLights {
		limen::stl::vector<SceneLight> entities;
	};

	void gatherSceneLights( limen::Object& self, SceneLights& lights ) {
		auto graph = this->getGraph();
		auto& controller = this->getController();
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
		auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();
		auto& entities = lights.entities; entities.reserve(graph.size() / 2);

		metadata.lights.clear(); metadata.lights.reserve(metadata.light.max);

		// cached: walking every entity each frame to find a couple of hundred lights was the cost
		// rebuilt when the scene graph is a new snapshot or a light is created or destroyed
		struct LightList {
			std::optional<decltype(graph)> snapshot;
			size_t revision = (size_t) -1;
			limen::stl::vector<limen::Entity*> lights;
		};
		static thread_local LightList lightList;
		if ( !lightList.snapshot || &lightList.snapshot->get() != &graph.get() || lightList.revision != limen::LightBehavior::revision.load() ) {
			lightList.revision = limen::LightBehavior::revision.load();
			lightList.snapshot.emplace( graph );
			lightList.lights.clear();
			for ( auto entity : graph ) if ( entity->hasComponent<limen::LightBehavior::State>() ) lightList.lights.emplace_back( entity );
		}
		for ( auto entity : lightList.lights ) {
			// ignore this scene, our controller, and anything that isn't actually a light
			if ( entity == this || entity == &controller || !entity->hasComponent<limen::LightBehavior::State>() ) continue;
			auto& metadata = entity->getComponent<limen::LightBehavior::State>();
			// an off light stays in the buffer at zero power: the GI grid's masks index buffer slots, so switching one off must not shift the rest
			auto flatten = limen::transform::flatten( entity->getComponent<pod::Transform<>>() );
			const float lit = metadata.power * metadata.level; // switched and patterned
			SceneLight& info = entities.emplace_back(SceneLight{
				.entity = entity,
				.position = flatten.position,
				.range = MAX(metadata.radius.x, metadata.radius.y),
				.color = metadata.color,
				.intensity = lit,
				.distance = limen::vector::magnitude( limen::vector::subtract( flatten.position, controllerTransform.position ) ),
				.bias = metadata.bias,
				.type = metadata.dynamic ? -metadata.type : metadata.type, // negative: moves
				.shadows = metadata.cast && metadata.map.enabled && lit > 0,
				.global = metadata.global,
				.map = metadata.map.enabled,
				.casts = metadata.cast && lit > 0 && !limen::renderer::caps().shadows,
			});
			// a spot's cone is about its forward, as its shadow map looks; others light all around
			if ( std::abs(metadata.type) == limen::LightBehavior::SPOT ) {
				constexpr float DEG_TO_RAD = 3.14159265358979f / 180.0f;
				const float outer = std::clamp( metadata.coneOuter, 0.01f, 180.0f );
				const float inner = std::clamp( metadata.coneInner, 0.0f, outer );
				info.direction = limen::vector::normalize( limen::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
				info.cosOuter = outer >= 180.0f ? -1.0f : std::cos( outer * DEG_TO_RAD );
				info.cosInner = std::cos( inner * DEG_TO_RAD );
				info.exponent = metadata.coneExponent;
				info.lobe = metadata.coneCosine ? 1.0f : 0.0f;
			}
			info.spread = std::clamp( metadata.spread, 0.0f, 45.0f ) * 3.14159265358979f / 180.0f;
			for ( size_t i = 0; i < 3; ++i ) info.attenuation[i] = metadata.attenuation[i];
			// a sun shines along its forward
			if ( std::abs(metadata.type) == limen::LightBehavior::DIRECTIONAL ) {
				info.direction = limen::vector::normalize( limen::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
			}
			// an area light faces its forward, its width along its right and its height along its up
			if ( std::abs(metadata.type) == limen::LightBehavior::AREA ) {
				info.direction = limen::vector::normalize( limen::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
				info.across = limen::vector::normalize( limen::quaternion::rotate( flatten.orientation, pod::Vector3f{ 1, 0, 0 } ) ) * ( metadata.size.x * 0.5f );
				info.along = limen::vector::normalize( limen::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 1, 0 } ) ) * ( metadata.size.y * 0.5f );
				info.recess = metadata.recess;
				info.glow = metadata.glow;
				info.wall = metadata.wall;
				info.wallEdge = float( metadata.wall > 0.0f ? metadata.wallEdge : limen::LightBehavior::NO_EDGE );
				info.wallHeight = metadata.wallHeight;
			}
		}
		// sorted by type and placement, not graph order, which varies between runs: the GI grid's masks index buffer slots and persist across runs
		// moving lights, which the masks skip, go last so their coming and going never shifts a static light's slot
		std::stable_sort( entities.begin(), entities.end(), []( const SceneLight& a, const SceneLight& b ) {
			const bool movesA = a.type <= 0, movesB = b.type <= 0;
			if ( movesA != movesB ) return movesB;
			const float ka[] = { (float) a.type, a.position.x, a.position.y, a.position.z, a.direction.x, a.direction.y, a.direction.z, a.range, a.cosOuter };
			const float kb[] = { (float) b.type, b.position.x, b.position.y, b.position.z, b.direction.x, b.direction.y, b.direction.z, b.range, b.cosOuter };
			return std::lexicographical_compare( std::begin( ka ), std::end( ka ), std::begin( kb ), std::end( kb ) );
		});
	}

	// frames a changed shadow map may wait behind nearer ones, see limen::LightBehavior::chooseRedraws
	constexpr uint64_t SHADOW_STARVE_FRAMES = 30;

	// closest first; only `shadow.max` keep their shadow maps
	void chooseShadowedLights( limen::Object& self, SceneLights& lights ) {
		auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();
		auto& entities = lights.entities;
		limen::stl::vector<size_t> indices(entities.size());
		std::iota(indices.begin(), indices.end(), 0);

		// prioritize closer lights; it would be nice to also prioritize lights in view, but because of VXGI it's not really something to do
		std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
			auto& l = entities[a];
			auto& r = entities[b];
			if ( l.global && !r.global ) return true;
			if ( !l.global && r.global ) return false;
			return l.distance < r.distance;
		});

		int32_t shadowUpdateThreshold = metadata.shadow.update; // how many shadow maps we should update, based on range
		int32_t shadowCount = metadata.shadow.max; // how many shadow maps we should pass, based on range
		if ( shadowCount <= 0 ) shadowCount = std::numeric_limits<int32_t>::max();

		// in-range mode lights that keep a shadow map
		limen::stl::vector<size_t> updates;
		for ( auto idx : indices ) {
			auto& info = entities[idx];
			if ( !info.shadows ) continue;
			// outside of top-k, disable
			if ( shadowCount-- <= 0 ) info.shadows = false;
			else if ( info.entity->getComponent<limen::LightBehavior::State>().renderer.mode == "in-range" ) updates.emplace_back( idx );
		}
		// other modes draw on their own schedule
		for ( auto& info : entities ) {
			if ( !info.map ) continue;
			auto& lightMetadata = info.entity->getComponent<limen::LightBehavior::State>();
			if ( lightMetadata.renderer.mode == "in-range" ) continue;
			info.due = limen::LightBehavior::scheduled( *info.entity );
			if ( info.due ) lightMetadata.drawn.frame = std::max<size_t>( limen::time::frame, 1 ); // last requested, as for in-range ones: the baker waits on it
		}
		// a map is redrawn when it may differ: never drawn, the light moved or a sun's cascades snapped a texel, something drawn changed within reach
		// per the renderer scene's `changed`, or `refresh` frames passed for what is unseen
		// `update` per frame, never-drawn first since their light has no shadow until then, then the longest unrefreshed; an unchanged map costs nothing
		const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
		auto& scene = limen::scene::current();
		const pod::Vector3f eye = limen::transform::flatten( scene.getCamera( scene.getController() ).transform ).position;
		const size_t now = limen::time::frame;
		limen::stl::vector<limen::LightBehavior::ShadowCandidate> candidates;
		for ( auto idx : updates ) {
			auto& info = entities[idx];
			auto& lightMetadata = info.entity->getComponent<limen::LightBehavior::State>();
			const bool sun = std::abs(info.type) == limen::LightBehavior::DIRECTIONAL;
			// position, direction, range and cone: what shapes its map
			uint64_t key = limen::algo::fnv_constants<uint64_t>::basis;
			for ( const float value : { info.position.x, info.position.y, info.position.z, info.direction.x, info.direction.y, info.direction.z, info.range, info.cosOuter } ) key = limen::algo::fnv1a<uint64_t>( value, key );
			// the map's reach: the light's range, or a sun's cascades about the eye
			pod::Vector4f reach = { info.position.x, info.position.y, info.position.z, info.range };
			if ( sun ) {
				const auto& cascades = lightMetadata.cascades;
				const pod::AABB world = limen::LightBehavior::bakesTheWorld( *info.entity );
				const bool whole = world.min.x <= world.max.x;
				key = limen::algo::fnv1a<uint64_t>( limen::LightBehavior::cascadeKey( cascades, limen::transform::flatten( info.entity->getComponent<pod::Transform<>>() ).orientation, eye, lightMetadata.map.size.x, whole ? &world : NULL ), key );
				reach = { eye.x, eye.y, eye.z, cascades.empty() ? 1.0e9f : cascades.back() * 1.02f + std::max( cascades.back() * 2.0f, 80.0f ) };
				if ( whole ) {
					const pod::Vector3f centre = ( world.min + world.max ) * 0.5f;
					reach = { centre.x, centre.y, centre.z, limen::vector::norm( world.max - world.min ) * 0.5f };
				}
			}
			auto& drawn = lightMetadata.drawn;
			const bool never = drawn.frame == 0; // the backend draws a request that frame or the next
			if ( !metadata.shadow.cache || never || drawn.key != key || ( metadata.shadow.refresh > 0 && now - drawn.frame >= metadata.shadow.refresh ) || limen::renderer::changedWithin( graphScene, reach ) ) drawn.dirty = true;
			// cache off: every map every frame, nearest first
			candidates.emplace_back( limen::LightBehavior::ShadowCandidate{ idx, never, drawn.dirty, metadata.shadow.cache ? uint64_t( drawn.frame ) : 0ull } );
			drawn.key = key;
		}
		for ( auto idx : limen::LightBehavior::chooseRedraws( candidates, shadowUpdateThreshold > 0 ? size_t( shadowUpdateThreshold ) : 0, now, SHADOW_STARVE_FRAMES ) ) {
			limen::LightBehavior::updateViews( *entities[idx].entity ); // drawn from where the light is now
			entities[idx].due = true;
			auto& drawn = entities[idx].entity->getComponent<limen::LightBehavior::State>().drawn;
			drawn.frame = std::max<size_t>( now, 1 );
			drawn.dirty = false;
		}
		// a map never drawn and not due is not read; the backend decides as it assigns map slots
	}

	// every light, with the shadow map slots the backend assigns
	void fillLightBuffer( limen::Object& self, SceneLights& lights ) {
		auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();
		auto& entities = lights.entities;
		constexpr uint32_t MODE_SPLIT = 0;
		// a point light's 6 views are one cube entry, or deprecated 6 2D maps; else one entry per view
		const auto viewsOf = [&]( const SceneLight& info ) { return info.map ? info.entity->getComponent<limen::LightBehavior::State>().map.views : 1u; };
		const auto typeMapOf = [&]( const SceneLight& info, uint32_t views ) { return info.map && metadata.shadow.typeMap > MODE_SPLIT && views == 6 ? metadata.shadow.typeMap : MODE_SPLIT; };
		const auto entriesOf = [&]( const SceneLight& info ) { const uint32_t views = viewsOf( info ); return typeMapOf( info, views ) > MODE_SPLIT ? 1u : views; };

		// an entry a slot, lit or not, up to the shaders' per-tile list: the still lights in their order, then the moving ones, whose slots are kept for them
		constexpr size_t SLOTS = 256;
		limen::stl::vector<uint8_t> placed( entities.size(), 0 ), lit( entities.size(), 0 );
		{
			size_t moving = 0, used = 0;
			for ( const auto& info : entities ) if ( info.type <= 0 ) moving += entriesOf( info );
			for ( size_t i = 0; i < entities.size(); ++i ) {
				const size_t entries = entriesOf( entities[i] ), kept = entities[i].type <= 0 ? 0 : moving;
				if ( used + entries + kept > SLOTS ) continue;
				placed[i] = 1;
				used += entries;
			}
		}
		// lit: `light.max` entries, of the lights nearest the player (suns and global ones first); the rest stay in their slots at no power, the GI grid's masks are the slots'
		{
			limen::stl::vector<size_t> order;
			for ( size_t i = 0; i < entities.size(); ++i ) if ( placed[i] && entities[i].intensity > 0.0f ) order.emplace_back( i );
			const auto everywhere = [&]( const SceneLight& info ) { return info.global || std::abs( info.type ) == limen::LightBehavior::DIRECTIONAL; };
			std::stable_sort( order.begin(), order.end(), [&]( size_t a, size_t b ) {
				if ( everywhere( entities[a] ) != everywhere( entities[b] ) ) return everywhere( entities[a] );
				return entities[a].distance < entities[b].distance;
			} );
			size_t left = metadata.light.max;
			for ( const auto i : order ) {
				const size_t entries = entriesOf( entities[i] );
				if ( entries > left ) continue;
				lit[i] = 1;
				left -= entries;
			}
		}
		limen::stl::vector<limen::renderer::Shadow> shadows;

		for ( uint32_t i = 0; i < entities.size(); ++i ) {
			auto& info = entities[i];
			limen::Entity* entity = info.entity;
			auto& lightMetadata = entity->getComponent<limen::LightBehavior::State>();
			auto& lightCamera = entity->getComponent<pod::Camera>();
			const uint32_t views = viewsOf( info );
			const uint32_t typeMap = typeMapOf( info, views );
			const size_t first = metadata.lights.size();
			const float intensity = lit[i] ? info.intensity : 0.0f;

			if ( info.map ) lightMetadata.renderer.rendered = true;
			if ( placed[i] ) {
				if ( typeMap > MODE_SPLIT ) {
					metadata.lights.emplace_back(pod::Light{
						.view = limen::camera::view( lightCamera,0),
						.projection = limen::camera::projection( lightCamera,0),
						.position = info.position,
						.range = info.range,
						.color = info.color,
						.intensity = intensity,
						.type = info.type,
						.typeMap = (int32_t) typeMap,
						.indexMap = -1,
						.depthBias = info.bias,
						.direction = info.direction,
						.cosOuter = info.cosOuter,
						.cosInner = info.cosInner,
						.exponent = info.exponent,
						.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
						.across = info.across,
						.lobe = info.lobe,
						.along = info.along,
						.recess = info.recess,
						.glow = info.glow,
						.wall = info.wall,
						.wallEdge = info.wallEdge,
						.wallHeight = info.wallHeight,
					});
				} else {
					// a cascaded sun has an entry per cascade, each lighting from its distance to the next; the last lights the rest
					const limen::stl::vector<float>* cascades = info.map && std::abs(info.type) == limen::LightBehavior::DIRECTIONAL && views > 1 ? &lightMetadata.cascades : nullptr;
					for ( size_t view = 0; view < views; ++view ) {
						const float cascadeNear = cascades && view > 0 && view - 1 < cascades->size() ? (*cascades)[view - 1] : 0.0f;
						const float cascadeFar = !cascades ? 0.0f : ( view + 1 < views && view < cascades->size() ? (*cascades)[view] : 1.0e9f );

						metadata.lights.emplace_back(pod::Light{
							.view = info.map ? limen::camera::view( lightCamera,view) : limen::matrix::identity(),
							.projection = info.map ? limen::camera::projection( lightCamera,view) : limen::matrix::identity(),
							.position = info.position,
							.range = info.range,
							.color = info.color,
							.intensity = intensity,
							.type = info.type,
							.typeMap = 0,
							.indexMap = info.casts && lit[i] ? pod::Light::CASTS : -1,
							.depthBias = info.bias,
							.direction = info.direction,
							.cosOuter = info.cosOuter,
							.cosInner = info.cosInner,
							.exponent = info.exponent,
							.cascadeNear = cascadeNear,
							.cascadeFar = cascadeFar,
							.spread = info.spread,
							.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
							.across = info.across,
							.lobe = info.lobe,
							.along = info.along,
							.recess = info.recess,
							.glow = info.glow,
							.wall = info.wall,
							.wallEdge = info.wallEdge,
							.wallHeight = info.wallHeight,
						});
					}
				}
			}
			// its map, read through its entries when it casts this frame
			if ( !info.map ) continue;
			auto& shadow = shadows.emplace_back( limen::renderer::Shadow{
				.owner = entity->uid(),
				.light = (uint32_t) first,
				.count = info.shadows && lit[i] ? (uint32_t) ( metadata.lights.size() - first ) : 0u,
				.typeMap = typeMap,
				.size = lightMetadata.map.size,
				.bias = { lightMetadata.map.constant, lightMetadata.map.slope, lightMetadata.map.clamp },
				.due = info.due,
			} );
			for ( uint32_t view = 0; view < views; ++view ) shadow.views.emplace_back( limen::renderer::Eye{ limen::camera::view( lightCamera,view), limen::camera::projection( lightCamera,view) } );
		}

		// null-terminator
		metadata.lights.emplace_back(pod::Light{});
		if ( limen::renderer::caps().shadows && this->hasComponent<pod::SceneView>() && this->getComponent<pod::SceneView>().id ) {
			limen::renderer::setShadows( this->getComponent<pod::SceneView>().id, shadows );
			// skips the terminator
			for ( auto& shadow : shadows ) for ( uint32_t i = 0; i < shadow.count && shadow.light + i + 1 < metadata.lights.size(); ++i )
				metadata.lights[shadow.light + i].indexMap = shadow.map >= 0 ? shadow.map + ( shadow.typeMap == MODE_SPLIT ? (int32_t) i : 0 ) : -1;
		}

		limen::renderer::uploadArray( limen::graph::ofCurrentScene<limen::graph::Drawn>().scene, limen::renderer::SceneArray::LIGHTS, (const void*) metadata.lights.data(), metadata.lights.size() * sizeof(pod::Light) );
	#if !LIMEN_ENV_DREAMCAST
		// lights changed from last frame, in any order, touch the field again, see limen::gi::fieldIdle
		{
			static uint64_t before = 0;
			limen::gi::setLightEpoch( limen::gi::lightEpoch( metadata.lights.data(), metadata.lights.size() ) ); // the static lights and their slots the grid's masks are built for
			limen::gi::wantLightWords( metadata.lights.size() ); // mask room; the graph's tick grows the buffer when short
			const uint64_t now = limen::gi::lightsHash( metadata.lights.data(), metadata.lights.size() );
			if ( now != before ) { before = now; limen::gi::fieldTouched(); }
		}
	#endif
	}


	void updateLights( limen::Object& self ) {
		auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();
		if ( limen::renderer::caps().lights ) { // a backend without lights has no light buffer
			SceneLights lights;
			gatherSceneLights( self, lights );
			chooseShadowedLights( self, lights );
			fillLightBuffer( self, lights );
		}
	}

	// a frame's view and shading settings; the backend writes its passes' uniforms from them
	void feedView( limen::Object& self, limen::ExtSceneBehavior::State& metadata ) {
		if ( !this->hasComponent<pod::SceneView>() ) return;
		const auto id = this->getComponent<pod::SceneView>().id;
		if ( !id ) return;
		// the scene's graph and its time
		{
			const auto graphScene = limen::graph::ofCurrentScene<limen::graph::Drawn>().scene;
			limen::renderer::setScene( id, graphScene );
			const float time[4] = { float( limen::physics::time::current ), limen::physics::time::delta, float( limen::time::frame & 0xFFFFFF ), 0.0f };
			limen::renderer::uploadArray( graphScene, limen::renderer::SceneArray::TIME, (const void*) time, sizeof( time ) );
		}
		auto& camera = this->getCamera( this->getController() );

		limen::renderer::Camera eyes;
		eyes.count = 2;
		for ( auto i = 0; i < 2; ++i ) {
			eyes.eyes[i] = { limen::camera::view( camera, i ), limen::camera::projection( camera, i ) };
			eyes.sky[i] = limen::camera::view( camera, i + 2 < limen::camera::maxViews ? i + 2 : i ); // sky camera views follow the eyes'
		}
		eyes.position = limen::camera::eye( camera, 0 );
		// portals: an eye past the opening its body is in sees from where it goes; what it sees through them is drawn after what it sees
		{
			auto& controller = this->getController();
			const uint32_t in = controller.hasComponent<pod::PhysicsBody>() ? controller.getComponent<pod::PhysicsBody>().portal : 0;
			pod::Matrix4f back;
			pod::Vector3f moved;
			// the 3D sky's camera: where it is and its scale (its room is seen from it as the eye is from the world's origin, over its scale)
			pod::Vector4f sky = {};
			if ( auto* entity = limen::SkyCameraBehavior::of( *this ) ) {
				const auto at = entity->getComponent<pod::Transform<>>().position; // (as limen::Scene::getCamera places its camera)
				sky = { at.x, at.y, at.z, std::max( entity->getComponent<limen::SkyCameraBehavior::State>().scale, 0.001f ) };
			}
			if ( limen::portal::through( eyes.position, in, back, moved ) ) {
				for ( auto i = 0; i < 2; ++i ) {
					eyes.eyes[i].view = eyes.eyes[i].view * back;
					// (the sky's room as the eye sees it from where it went: its view turned so, from its sky camera)
					if ( sky.w <= 0.0f ) continue;
					auto& view = eyes.sky[i];
					view = eyes.eyes[i].view;
					const auto eye = limen::matrix::inverse( view );
					const pod::Vector3f at = pod::Vector3f{ sky.x, sky.y, sky.z } + pod::Vector3f{ eye(0,3), eye(1,3), eye(2,3) } / sky.w;
					for ( int r = 0; r < 3; ++r ) view(r,3) = -( view(r,0) * at.x + view(r,1) * at.y + view(r,2) * at.z );
				}
				eyes.position = moved;
			}
			auto portals = limen::portal::views( eyes.eyes[0].view, eyes.eyes[0].projection, eyes.position );
			portals.sky = sky;
			limen::renderer::setPortals( id, portals );
			// what each of its eyes may see of the world by its own visibility (a BSP's PVS)
			if ( limen::renderer::takesSeen() && this->hasComponent<limen::WorldRegionBehavior::State>() ) {
				static limen::renderer::ViewSeen seen;
				limen::WorldRegionBehavior::seen( *this, eyes.position, portals, seen );
				limen::renderer::setSeen( id, seen );
			}
		}

		// accumulation restarts when the view moves; the backend's too, in setCamera
		static limen::stl::unordered_map<size_t, pod::Matrix4f> lastViews;
		auto& lastView = lastViews[this->uid()];
		if ( !limen::matrix::equals( eyes.eyes[0].view, lastView, 0.0001f ) ) {
			lastView = eyes.eyes[0].view;
			metadata.shader.frameAccumulateReset = true;
		}

		limen::renderer::ViewSettings settings;
		// ambient: a map's own (its sky's) while it is in, else the scene's
		{
			const auto& scenery = limen::graph::ofCurrentScene<limen::graph::Scenery>();
			std::lock_guard<std::mutex> lock( *limen::graph::ofCurrentScene<limen::graph::Resources>().mutex );
			settings.ambient = metadata.light.ambient;
			if ( !limen::property::isUnset( scenery.ambient.x ) ) { settings.ambient.x = scenery.ambient.x; settings.ambient.y = scenery.ambient.y; settings.ambient.z = scenery.ambient.z; }
		}
		settings.exposure = metadata.light.exposure;
		settings.gamma = metadata.light.gamma;
		settings.curve = metadata.light.curve;
		{
			const auto& a = metadata.light.adaptation;
			settings.adaptation = { a.enabled, a.min, a.max, a.rate, a.bright, a.target, a.floor, a.hold };
		}
		settings.fog.color = metadata.fog.color;
		settings.fog.stepScale = metadata.fog.stepScale;
		settings.fog.offset = metadata.fog.density.offset * (float) metadata.fog.density.timescale * (float) limen::physics::time::current;
		settings.fog.densityScale = metadata.fog.density.scale;
		settings.fog.range = metadata.fog.range;
		settings.fog.densityThreshold = metadata.fog.density.threshold;
		settings.fog.densityMultiplier = metadata.fog.density.multiplier;
		settings.fog.absorption = metadata.fog.absorbtion;
		// distance fog: the scene's own, else its graph's
		if ( metadata.fog.distance.z > 0.0f ) { settings.fog.distance = metadata.fog.distance; settings.fog.distanceColor = metadata.fog.distanceColor; }
		else {
			const auto& scenery = limen::graph::ofCurrentScene<limen::graph::Scenery>();
			std::lock_guard<std::mutex> lock( *limen::graph::ofCurrentScene<limen::graph::Resources>().mutex );
			settings.fog.distance = scenery.fog.distance; settings.fog.distanceColor = scenery.fog.color;
		}
		{
			// water above the eye tints the whole view
			pod::Medium water;
			if ( limen::physics::waterAt( limen::physics::getWorld(), eyes.position, water, 0.3f ) ) {
				settings.water.under = true;
				settings.water.surface = std::min( water.surface, water.max.y );
				settings.water.color = { water.fog.x, water.fog.y, water.fog.z };
				settings.water.end = water.fogEnd;
			}
		}
		settings.maxShadows = metadata.shadow.max;
		settings.shadowSamples = std::max( 0, metadata.shadow.samples );
		settings.lightmaps = metadata.light.useLightmaps;
		settings.mode = metadata.shader.mode;
		settings.scalar = metadata.shader.scalar;
		settings.parameters = metadata.shader.parameters;
		settings.frame = metadata.shader.frameAccumulate;
		settings.bloom = { metadata.bloom.threshold, metadata.bloom.smoothness, metadata.bloom.size, metadata.bloom.scale };
		settings.dof = { metadata.dof.distance, metadata.dof.range, metadata.dof.maxCoc, metadata.dof.speed, metadata.dof.autofocus };
		settings.rt = metadata.rt;
		metadata.rt.rebuild = false; // one-shot: the view holds it until done
	#if !LIMEN_ENV_DREAMCAST
		// all ones for a while after the static world's grid is built, see limen::gi::warmFrames
		if ( limen::gi::warmFrames > 0 ) { --limen::gi::warmFrames; settings.frame = 0xFFFFFFFFu; }
	#endif
		// a map's 3D sky camera scale, for depth of field
		{
			auto* entity = limen::SkyCameraBehavior::of( *this );
			settings.skyScale = entity ? entity->getComponent<limen::SkyCameraBehavior::State>().scale : 0.0f;
		}
		limen::renderer::setSettings( id, settings );
		limen::renderer::ViewGI given; // (the GI's inputs it was given: its feeds' too)
	#if !LIMEN_ENV_DREAMCAST
		// GI inputs: moving bodies as proxy shapes, and whether the field and dynamics are idle; warm-up runs every pass
		if ( limen::renderer::caps().gi ) {
			static_assert( limen::renderer::ViewGI::PROXIES == limen::gi::PROXIES );
			const bool warm = settings.frame == 0xFFFFFFFFu;
			limen::renderer::ViewGI gi;
			gi.count = limen::gi::gatherProxies( gi.center, gi.extent, gi.rotation, gi.albedo, limen::gi::PROXIES, eyes.position );
			gi.dynamicFrozen = limen::gi::dynamicFrozen( eyes.position, warm );
			gi.lightEpoch = limen::gi::lightMasksOn() ? limen::gi::currentLightEpoch() : 0u;
			// what the field passes read beyond the buffers: body proxies and the ambient light
			uint64_t inputs = limen::gi::proxiesHash( gi.center, gi.extent, gi.rotation, gi.albedo, gi.count );
			inputs = limen::algo::fnv1a<uint64_t>( settings.ambient, inputs );
			for ( const uint32_t word : { uint32_t( settings.lightmaps ), uint32_t( settings.maxShadows ), uint32_t( settings.shadowSamples ) } ) inputs = limen::algo::fnv1a<uint64_t>( word, inputs );
			gi.fieldIdle = limen::gi::fieldIdle( inputs, warm );
			limen::renderer::setGI( id, gi );
			given = gi;
		}
	#endif
		limen::renderer::setCamera( id, eyes );
		// its cameras that screens show, shaded as it is
		limen::FeedBehavior::draw( self, limen::graph::ofCurrentScene<limen::graph::Drawn>().scene, settings, given, eyes.position );
	}
}

void limen::ExtSceneBehavior::tick( limen::Object& self ) {
	limen::asset::processQueue();
	limen::asset::processIO();
	
	auto& metadata = this->getComponent<limen::ExtSceneBehavior::State>();
	limen::hook::call("game:Frame.Start");

	accumulateFrames( metadata );
	playLagSound( self );
//	limen::renderer::states::frameAccumulate = metadata.shader.frameAccumulate;
//	limen::renderer::states::frameAccumulateReset = metadata.shader.frameAccumulateReset;
	printWorldTree();
	takeScreenshot();
#if LIMEN_USE_OPENAL
	updateSoundListener( self );
#endif
	regainControl( self );
	if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) {
		metadata.shader.parameters[metadata.shader.time] = limen::physics::time::current;
	}
	feedImages( self );
	updateLights( self );

	feedView( self, metadata );
}
void limen::ExtSceneBehavior::render( limen::Object& self ) {}
void limen::ExtSceneBehavior::destroy( limen::Object& self ) {
	if ( this->hasComponent<pod::SceneView>() ) {
		auto& view = this->getComponent<pod::SceneView>();
		limen::renderer::destroyView( view.id ); // unless its unload already did
		limen::renderer::destroyTexture( view.sky );
		view.id = 0; view.sky = 0;
	}
	limen::FeedBehavior::release( self );
}
#undef this

const limen::property::Table& limen::ExtSceneBehavior::State::properties() {
	using Self = limen::ExtSceneBehavior::State;
	static const auto table = limen::property::table<Self>( "scene", {
		LIMEN_PROPERTY( light.enabled, "light.enabled", "lighting on" ),
		LIMEN_PROPERTY( light.max, "light.max", "max lights (256 per tile)" ).range( 0, 256 ),
		LIMEN_PROPERTY( light.ambient, "light.ambient", "ambient light" ),
		LIMEN_PROPERTY( light.exposure, "light.exposure", "exposure" ).min( 0 ),
		LIMEN_PROPERTY( light.gamma, "light.gamma", "gamma" ).min( 0 ),
		LIMEN_PROPERTY( light.curve, "light.curve", "how the frame is shown: 1 - e^-x, or linear (white at 1, Source's)" ).named( { { "exponential", 0 }, { "linear", 1 } } ),
		LIMEN_PROPERTY( light.adaptation.enabled, "light.adaptation.enabled", "exposure found from how bright the frame is (Source's auto exposure)" ),
		LIMEN_PROPERTY( light.adaptation.min, "light.adaptation.min", "least exposure it takes" ).min( 0 ),
		LIMEN_PROPERTY( light.adaptation.max, "light.adaptation.max", "most exposure it takes" ).min( 0 ),
		LIMEN_PROPERTY( light.adaptation.rate, "light.adaptation.rate", "how fast it goes there (0: at once)" ).min( 0 ),
		LIMEN_PROPERTY( light.adaptation.bright, "light.adaptation.bright", "the brightest share of the frame..." ).range( 0.001, 0.5 ),
		LIMEN_PROPERTY( light.adaptation.target, "light.adaptation.target", "...is shown this bright" ).range( 0.01, 1 ),
		LIMEN_PROPERTY( light.adaptation.floor, "light.adaptation.floor", "unless its middle would show darker than this" ).range( 0, 1 ),
		LIMEN_PROPERTY( light.adaptation.hold, "light.adaptation.hold", "an exposure held instead (below 0: none)" ),
		LIMEN_PROPERTY( light.useLightmaps, "light.lightmaps", "draw lightmaps" ),
		LIMEN_PROPERTY( bloom.threshold, "light.bloom.threshold", "bloom threshold" ),
		LIMEN_PROPERTY( bloom.smoothness, "light.bloom.smoothness", "bloom falloff" ).min( 0 ),
		LIMEN_PROPERTY( bloom.size, "light.bloom.size", "bloom width, texels" ).range( 1, 32 ),
		LIMEN_PROPERTY( bloom.scale, "light.bloom.scale", "bloom strength" ).min( 0 ),
		LIMEN_PROPERTY( dof.distance, "light.dof.distance", "focus distance, metres" ).min( 0 ),
		LIMEN_PROPERTY( dof.range, "light.dof.range", "focus range, metres" ).min( 0 ),
		LIMEN_PROPERTY( dof.maxCoc, "light.dof.maxCoc", "max blur (circle of confusion)" ).min( 0 ),
		LIMEN_PROPERTY( dof.autofocus, "light.dof.autofocus", "focus on what is looked at" ),
		LIMEN_PROPERTY( dof.speed, "light.dof.speed", "focus speed" ).min( 0 ),
		LIMEN_PROPERTY( shadow.enabled, "light.shadows.enabled", "lights cast shadows" ),
		LIMEN_PROPERTY( shadow.samples, "light.shadows.samples", "shadow taps" ).min( 0 ),
		LIMEN_PROPERTY( shadow.max, "light.shadows.max", "max shadow maps" ).min( 0 ),
		LIMEN_PROPERTY( shadow.update, "light.shadows.update", "changed shadow maps drawn per frame" ),
		LIMEN_PROPERTY( shadow.refresh, "light.shadows.refresh", "forced redraw interval, frames; 0 = never" ),
		LIMEN_PROPERTY( shadow.cache, "light.shadows.cache", "skip unchanged shadow maps" ),
		LIMEN_PROPERTY( shadow.typeMap, "light.shadows.map type", "shadow map type" ),
		LIMEN_PROPERTY( fog.color, "light.fog.color", "volume fog colour" ),
		LIMEN_PROPERTY( fog.stepScale, "light.fog.step scale", "volume fog step" ),
		LIMEN_PROPERTY( fog.absorbtion, "light.fog.absorbtion", "volume fog absorption" ),
		LIMEN_PROPERTY( fog.range, "light.fog.range", "volume fog near and far" ),
		LIMEN_PROPERTY( fog.density.offset, "light.fog.density.offset", "fog noise offset over time" ),
		LIMEN_PROPERTY( fog.density.timescale, "light.fog.density.timescale", "fog noise speed" ),
		LIMEN_PROPERTY( fog.density.threshold, "light.fog.density.threshold", "fog noise cutoff" ),
		LIMEN_PROPERTY( fog.density.multiplier, "light.fog.density.multiplier", "fog density" ),
		LIMEN_PROPERTY( fog.density.scale, "light.fog.density.scale", "fog noise size" ),
		LIMEN_PROPERTY( fog.distance.x, "light.fog.distance.from", "distance fog start, metres" ),
		LIMEN_PROPERTY( fog.distance.y, "light.fog.distance.to", "distance fog end, metres" ),
		LIMEN_PROPERTY( fog.distance.z, "light.fog.distance.most", "distance fog max; 0 = the graph's" ).range( 0, 1 ),
		LIMEN_PROPERTY( fog.distanceColor, "light.fog.distance.color", "distance fog colour" ),
		LIMEN_PROPERTY( sky.box.filename, "sky.box.filename", "skybox faces (%d: front, back, up, down, right, left)" ).effects( SKY ).file( &::facesOf ),
		LIMEN_PROPERTY( shader.mode, "system.renderer.shader.mode", "debug shading mode" ),
		LIMEN_PROPERTY( shader.scalar, "system.renderer.shader.scalar", "shading mode scalar" ),
		LIMEN_PROPERTY( shader.parameters, "system.renderer.shader.parameters", "shading mode parameters" ),
		LIMEN_PROPERTY( shader.time, "system.renderer.shader.time", "time parameter index; -1 = none" ).range( -1, 3 ),
		LIMEN_PROPERTY( shader.frameAccumulateLimit, "system.renderer.shader.frame accumulate limit", "max accumulated frames; 0 = unlimited" ),
		LIMEN_PROPERTY( shader.init3D, "system.renderer.shader.init 3D", "make the 3D view" ),
		LIMEN_PROPERTY( framebuffer.scale, "system.renderer.scale", "render scale of the window" ).range( 0.1, 4 ).effects( SCALE ),
		LIMEN_PROPERTY( clearValues, "system.renderer.clear values", "attachment clear values" ),
		LIMEN_PROPERTY( rt.maxDistance, "rt.maxDistance", "max ray distance" ),
		LIMEN_PROPERTY( rt.lightClearance, "rt.lightClearance", "ray start offset from lights" ),
		LIMEN_PROPERTY( rt.tail, "rt.tail", "path tracer tail" ),
		LIMEN_PROPERTY( rt.extrapolate, "rt.extrapolate", "path tracer extrapolation" ),
		LIMEN_PROPERTY( rt.field, "rt.field", "path tracer field" ),
		LIMEN_PROPERTY( rt.lagFrom, "rt.lagFrom", "history lag from" ),
		LIMEN_PROPERTY( rt.lagOver, "rt.lagOver", "history lag over" ),
		LIMEN_PROPERTY( rt.lagKeeps, "rt.lagKeeps", "history lag kept" ),
		LIMEN_PROPERTY( rt.lightShare, "rt.lightShare", "lights' share of samples" ),
		LIMEN_PROPERTY( rt.tailGrid, "rt.tailGrid", "tail grid" ),
		LIMEN_PROPERTY( rt.calibrate, "rt.calibrate", "calibration frames" ),
		LIMEN_PROPERTY( rt.split, "rt.split", "path tracer split" ),
		LIMEN_PROPERTY( rt.sparse, "rt.sparse", "path tracer sparseness" ),
		LIMEN_PROPERTY( rt.checker, "rt.checker", "path tracer checkerboard" ),
		LIMEN_PROPERTY( rt.fireflies, "rt.fireflies", "firefly threshold" ),
		LIMEN_PROPERTY( rt.skyLight, "rt.skyLight", "sky light amount" ),
		LIMEN_PROPERTY( rt.samples, "rt.samples", "paths per pixel per frame" ),
		LIMEN_PROPERTY( rt.paths, "rt.paths", "path vertices" ),
		LIMEN_PROPERTY( rt.temporal, "rt.temporal", "temporal filter" ),
		LIMEN_PROPERTY( rt.bakedGI, "rt.bakedGI", "paths lit by baked GI" ),
		LIMEN_PROPERTY( rt.accumulate, "rt.accumulate", "accumulate frames (reference)" ),
		LIMEN_PROPERTY( rt.accumulateLimit, "rt.accumulateLimit", "max accumulated frames" ),
		LIMEN_PROPERTY( rt.rebuild, "rt.rebuild", "rebuild the acceleration structure once" ),
		LIMEN_PROPERTY( noise.seed, "noise.seed", "fog noise seed; -1 = process's" ).effects( VIEW ),
		LIMEN_PROPERTY( noise.amplitude, "noise.amplitude", "fog noise amplitude" ).effects( VIEW ),
		LIMEN_PROPERTY( noise.size, "noise.size", "fog noise size" ).effects( VIEW ),
		LIMEN_PROPERTY( noise.coefficients, "noise.coefficients", "fog noise coefficients" ).effects( VIEW ),
		LIMEN_PROPERTY( post, "post", "post passes; override the renderer's by name" ).effects( VIEW ),
		LIMEN_PROPERTY( menus, "menus", "Gui per menu name; unset = /gui/<name>/main.json" ).file(),
		LIMEN_PROPERTY( volumes, "volumes", "audio volumes (bgm, sfx, voice); user's win" ),
		LIMEN_PROPERTY( pvr.lighting, "pvr.lighting", "PVR lighting overrides" ).effects( VIEW ),
		LIMEN_PROPERTY( pvr.shadows, "pvr.shadows", "PVR shadow overrides" ).effects( VIEW ),
		LIMEN_PROPERTY( bake.samples, "bake.samples", "bake paths per texel (ray tracing)" ).min( 1 ),
		LIMEN_PROPERTY( bake.bounces, "bake.bounces", "bake bounces; 0 = direct only" ).min( 0 ),
		LIMEN_PROPERTY( bake.lights, "bake.lights", "max lights (and shadows) in a bake" ).range( 1, 8192 ),
	} );
	return table;
}
namespace {
	// post params: each a number, true/false, or a list of numbers
	const limen::property::Codec& postParamsCodec() {
		using P = limen::renderer::PostParams;
		static const limen::property::Codec codec = []{
			auto c = limen::property::codecOf<P>(); // for pack and equality
			c.type = "params";
			c.reads = []( const limen::property::Codec&, void* f, const ext::json::Value& j ) {
				if ( !j.is_object() ) return false;
				const auto number = []( const ext::json::Value& v, double& out ) { if ( v.is_boolean() ) out = v.get<bool>() ? 1.0 : 0.0; else if ( v.is_number() ) out = v.get<double>(); else return false; return true; };
				P read;
				for ( const auto& [ key, value ] : j.items() ) {
					auto& values = read[key];
					double x;
					if ( number( value, x ) ) values = { x };
					else if ( value.is_array() ) { for ( const auto& v : value ) if ( number( v, x ) ) values.emplace_back( x ); }
					else return false;
				}
				*(P*) f = std::move( read );
				return true;
			};
			c.writes = []( const limen::property::Codec&, const void* f, ext::json::Value& j ) {
				j = ext::json::Value();
				for ( const auto& [ key, values ] : *(const P*) f ) {
					auto& at = j[key];
					if ( values.size() == 1 ) at = values[0];
					else { limen::property::emptyList( at ); for ( const auto v : values ) at.emplace_back( v ); }
				}
			};
			c.assigns = []( const limen::property::Codec& c, void* f, const void* fallback, const ext::json::Value& j ) { if ( !j.is_null() ) return c.read( f, j ); *(P*) f = *(const P*) fallback; return true; };
			return c;
		}();
		return codec;
	}
}
const limen::property::Table& limen::renderer::Post::properties() {
	using Self = limen::renderer::Post;
	static const auto table = limen::property::table<Self>( "post", {
		LIMEN_PROPERTY( name, "name", "name (overrides the renderer's pass)" ),
		LIMEN_PROPERTY( shader, "shader", "compute shader; none = renderer's" ).file(),
		LIMEN_PROPERTY( stage, "stage", "stage: lit (pre-tonemap), final; none = renderer's" ),
		LIMEN_PROPERTY( enabled, "enabled", "enabled; -1 = renderer's" ),
		[]{ auto p = LIMEN_PROPERTY( params, "params", "shader parameters by name: number or list" ); p.codec = &::postParamsCodec(); return p; }(),
	} );
	return table;
}
const limen::property::Table& limen::renderer::Display::properties() {
	using Self = limen::renderer::Display;
	static const auto table = limen::property::table<Self>( "display", {
		LIMEN_PROPERTY( gamma, "gamma", "the picture raised to 1 / gamma: above 1 brighter, below darker" ).min( 0.1 ).max( 4 ).effects( limen::settings::MENU ),
		LIMEN_PROPERTY( white, "white", "the nits white is shown at on an HDR display (a linear or PQ swapchain)" ).min( 1 ).max( 10000 ).effects( limen::settings::MENU ),
		LIMEN_PROPERTY( hdr, "hdr", "an HDR output where the display has one (its darks as an SDR monitor shows them); off: SDR" ).effects( limen::settings::RENDERER_AGAIN | limen::settings::MENU ),
	} );
	return table;
}
static limen::init::Registration displayBlock( []{ limen::settings::add( "window.display", limen::renderer::settings::display ); } );
namespace {
	// view scale and sky box apply now; view creation settings on the next view
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::ExtSceneBehavior::State>();
		if ( ( property.changes & limen::ExtSceneBehavior::SCALE ) && self.hasComponent<pod::SceneView>() && self.getComponent<pod::SceneView>().id ) limen::renderer::setScale( self.getComponent<pod::SceneView>().id, metadata.framebuffer.scale );
		if ( property.changes & limen::ExtSceneBehavior::SKY ) ::skyBox( self, metadata );
	}
	// older files: a "time" shader parameter becomes shader.time; a distance fog without `most` is full
	void upgrade( ext::json::Value& out ) {
		if ( !out.is_object() ) return;
		if ( out.contains( "system" ) && out["system"].contains( "renderer" ) && out["system"]["renderer"].contains( "shader" ) && out["system"]["renderer"]["shader"].contains( "parameters" ) ) {
			auto& shader = out["system"]["renderer"]["shader"];
			auto& parameters = shader["parameters"];
			if ( parameters.is_array() ) for ( size_t i = 0; i < parameters.size() && i < 4; ++i ) if ( parameters[i].is_string() ) {
				if ( parameters[i].as<limen::stl::string>( "" ) == "time" ) shader["time"] = (int) i;
				parameters[i] = 0.0f;
			}
		}
		if ( out.contains( "light" ) && out["light"].is_object() && out["light"].contains( "fog" ) && out["light"]["fog"].is_object() && out["light"]["fog"].contains( "distance" ) ) {
			auto& distance = out["light"]["fog"]["distance"];
			if ( distance.is_object() && !distance.contains( "most" ) ) distance["most"] = 1.0f;
		}
	}
	// engine.scenes.lights: defaults for every scene's `light.*` properties
	limen::ExtSceneBehavior::State& lights() { static limen::ExtSceneBehavior::State metadata; return metadata; }
	const limen::property::Table& lightsTable() { static const auto table = limen::property::under( limen::ExtSceneBehavior::State::properties(), "light", "lights" ); return table; }
	static limen::init::Registration sceneProperties( []{
		limen::settings::add( { "engine.scenes.lights", &::lightsTable(), &::lights(), "", {} } );
		limen::property::bind<limen::ExtSceneBehavior::State>( ::changed, ::upgrade );
		// `exporter`: the same table a graph's description is read with
		limen::property::bind( limen::property::Binding{ &limen::graph::Exporter::properties(), []( limen::Entity& entity ) -> void* { return entity.hasComponent<limen::ExtSceneBehavior::State>() ? (void*) &entity.getComponent<limen::ExtSceneBehavior::State>().exporter : nullptr; }, nullptr } );
	} );
}
