#include <uf/engine/property/entity.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/view.h>
#include "behavior.h"
#include <optional>
#include <chrono>

#include <uf/utils/time/time.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/io/iostream.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/transform.h>

#include <uf/utils/audio/audio.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>

#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/masterdata.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>

#include <uf/utils/io/fmt.h>
#include <fmt/chrono.h>
#include <uf/utils/io/inputs.h>


#include <uf/utils/window/payloads.h>

#include <uf/ext/ext.h>
#include <uf/ext/openvr/openvr.h>

#include "../light/behavior.h"
#include "../sky/camera.h"

#include <uf/engine/ext.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/editor/editor.h>
#include <uf/engine/io/io.h>
#include <uf/engine/property/unclaimed.h>
#include <uf/engine/gui/panel.h>

//#include "../../ext.h"
// #include "../../gui/gui.h"

UF_BEHAVIOR_REGISTER_CPP(ext::ExtSceneBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::ExtSceneBehavior, ticks = true, renders = false, thread = "") // hangs on initialization
#define this ((uf::Scene*) &self)

namespace {
	ext::ExtSceneBehavior::Metadata& lights();
	const uf::property::Table& lightsTable();
}
namespace {
	uf::stl::vector<pod::Component::userdata_t> detachedAudios;
	// last cursor-visibility we broadcast; hooks are state-change signals, not per-frame pulses
	bool lastCursorVisible = false;

	// the sky box: its faces (front, back, up, down, right, left: the cube's +x -x +y -y +z -z), flipped, stacked down one image, which the view draws behind everything
	void skyBox( uf::Object& self, ext::ExtSceneBehavior::Metadata& metadata ) {
		if ( !uf::scene::settings.sky ) return;
		if ( this->hasComponent<pod::SceneView>() && this->getComponent<pod::SceneView>().id ) {
			auto& view = this->getComponent<pod::SceneView>();
			const char* names[6] = { "front", "back", "up", "down", "right", "left" };
			pod::Image::container_t pixels;
			pod::Vector2ui size = { 0, 0 };
			size_t format = 0, bpp = 8, channels = 4;
			bool whole = true;
			for ( auto name : names ) {
				// a face through the asset system: the PC makes its dtex (cache://) as it reads it, which the Dreamcast reads (resolveURI prefers it there: the name made first)
				const auto filename = this->resolveURI( uf::string::replace( metadata.sky.box.filename, "%d", name ) );
				uf::stl::string uri = filename;
				if ( !uf::asset::has( uri ) ) { auto payload = uf::asset::resolveToPayload( filename, "" ); uri = uf::asset::load( payload ); }
				if ( uri.empty() ) { whole = false; break; }
				uf::Image image = uf::asset::get<uf::Image>( uri );
				uf::asset::remove( uri );
				const bool packed = uf::renderer::enums::Format::PVR_ARGB1555_TWID <= image.getFormat() && image.getFormat() <= uf::renderer::enums::Format::PVR_ARGB4444_VQ_MIPMAP; // (twiddled or compressed: as it is)
				if ( !packed ) image.flip();
				if ( size.x == 0 && size.y == 0 ) { size = image.getDimensions(); format = image.getFormat(); if ( packed ) { channels = std::max<size_t>( 1, image.getChannels() ); bpp = image.getBpp() / channels; } }
				else if ( size != image.getDimensions() || format != image.getFormat() ) { UF_MSG_WARNING( "the sky box's faces are not all one size and kind: {}", metadata.sky.box.filename ); whole = false; break; }
				const auto& p = image.getPixels();
				pixels.insert( pixels.end(), p.begin(), p.end() );
			}
			if ( whole && size.x > 0 && size.y > 0 ) {
				uf::Image cube;
				cube.loadFromBuffer( pixels, { size.x, size.y * 6 }, bpp, channels );
				if ( uf::renderer::enums::Format::PVR_ARGB1555_TWID <= format && format <= uf::renderer::enums::Format::PVR_ARGB4444_VQ_MIPMAP ) cube.setFormat( format );
				uf::renderer::TextureDesc desc;
				desc.kind = uf::renderer::TextureKind::CUBE;
				desc.layers = 6;
				view.sky = uf::renderer::createTexture( cube, desc );
				uf::renderer::setSky( view.id, view.sky );
			}
		}
	}
}

void ext::ExtSceneBehavior::initialize( uf::Object& self ) {
//	auto& assetLoader = this->getComponent<uf::asset>();
	auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();

	this->addHook( "system:Quit.%UID%", [&](ext::json::Value& payload){
		uf::renderer::settings::experimental::dedicatedThread = false;
		uf::ready = false;
	});

	this->addHook( "menu:Open", [&](ext::json::Value& payload){
		pod::payloads::menuOpen forward;
		forward.name = payload["name"];
		forward.metadata = payload["metadata"];
		this->callHook("menu:Open", forward);
	});
	this->addHook( "menu:Open", [&](pod::payloads::menuOpen& payload){
		// (a menu of a name opens once in two seconds: the key held that opens it)
		static uf::stl::unordered_map<uf::stl::string, double> opened;
		const double now = uf::time::current;
		auto at = opened.find( payload.name );
		if ( at == opened.end() || now - at->second >= 2.0 ) {
			opened[payload.name] = now;
			uf::stl::string key = payload.name;
			const auto said = metadata.menus.find( key );
			uf::Object& gui = this->loadChild( said != metadata.menus.end() ? said->second : "/gui/" + key + "/main.json", false );
			// (what it is opened with, over what its file says: a dialogue's line)
			if ( ext::json::isObject( payload.metadata ) ) if ( auto* origin = uf::description::originOf( gui ) ) {
				auto layer = uf::description::fromKeys( payload.metadata, true );
				origin->over.emplace_back( layer.get() );
				origin->own.emplace_back( std::move( layer ) );
			}
			gui.initialize();

			// an example to synthesize and playback speech
		/*
			ext::json::Value payload;
			payload["text"] = "Opening menu.";
			payload["prom"] = "./data/tmp/prom.wav";
			payload["callback"] = this->formatHookName("sound:Emit.%UID%");
			uf::hooks.call("llm:VALL-E.synthesize", payload);
		*/
		};
	});

	// I don't think this ever gets called
	this->addHook( "world:Entity.LoadAsset", [&](pod::payloads::assetLoad& payload){
		if ( !payload.object ) return;

		uf::asset::load(this->formatHookName("asset:Load.%UID%", payload.object.uid), payload);
	});
	this->addHook( "shader:Update.%UID%", [&](ext::json::Value& json){
		metadata.shader.mode = json["mode"].as<uint32_t>();
		metadata.shader.scalar = json["scalar"].as<uint32_t>();
		metadata.shader.parameters = uf::vector::decode( json["parameters"], metadata.shader.parameters );
		// (the one that says "time" is the time's)
		if ( ext::json::isArray( json["parameters"] ) ) ext::json::forEach( json["parameters"], [&]( uint32_t i, const ext::json::Value& value ){
			if ( value.is<uf::stl::string>() && value.as<uf::stl::string>() == "time" ) metadata.shader.time = i;
		});
		if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) {
			metadata.shader.parameters[metadata.shader.time] = uf::physics::time::current;
		}
	});
	/* store viewport size */	
	/* Spawn an entity */
	this->addHook( "entity:Spawn", [&](pod::payloads::entitySpawn& payload){
		if ( payload.parent.uid ) {
			payload.parent.pointer = (uf::Object*) this->globalFindByUid(payload.parent.uid);
		}
		if ( !payload.parent.pointer ) payload.parent.pointer = this;

		uf::Object* child = NULL;

		if ( payload.filename != "" ) child = payload.parent.pointer->loadChildPointer( payload.filename );
		else child = payload.parent.pointer->loadChildPointer( payload.metadata );


		if ( !child ) return;
		auto& transform = child->getComponent<pod::Transform<>>();
		if ( payload.transform.position != pod::Vector3f{0,0,0} ) transform.position = payload.transform.position;
		if ( payload.transform.orientation != uf::quaternion::identity() ) transform.orientation = payload.transform.orientation;
		if ( !payload.transform.reference ) transform.reference = payload.transform.reference;
	});

	// a restart: its view and sky box went with the renderer, made again with the next one
	this->addHook( "renderer:Lost", [&](){
		if ( !this->hasComponent<pod::SceneView>() ) return;
		auto& view = this->getComponent<pod::SceneView>();
		view.lost = view.id != 0;
		view.id = 0; view.sky = 0;
	});
	this->addHook( "renderer:Gained", [&](){
		if ( !this->hasComponent<pod::SceneView>() || !this->getComponent<pod::SceneView>().lost ) return;
		this->getComponent<pod::SceneView>().lost = false;
		this->callHook( "engine:Init3D.%UID%" );
		::skyBox( self, metadata );
	});
	this->addHook( "engine:Init3D.%UID%", [&](){
		// the renderer's view of the scene (its render mode, an upscaler's scale, VR's eyes and the scene's post passes are the backend's)
		auto& view = this->getComponent<pod::SceneView>();
		if ( !view.id ) {
			uf::renderer::ViewDesc desc;
			desc.noise = metadata.noise; desc.post = metadata.post; desc.pvr = metadata.pvr;
			view.id = uf::renderer::createView( desc );
		}
		uf::renderer::states::rebuild = true;
	});


	// read over the settings' (engine.scenes.lights and .rt: what it does not say)
	uf::description::load( self, uf::graph::Exporter::properties(), &metadata.exporter );
	uf::property::copy( ::lightsTable(), &metadata, &::lights() );
	metadata.rt = uf::scene::settings.rt;
	uf::description::load( self, metadata );
	metadata.light.max = std::min<uint32_t>( metadata.light.max, 256u ); // (what the deferred shading lists for a tile of the frame: TILE_LIGHTS_MAX of common/lighttiles.slangh; the lights after it would not be lit)
	// its volumes are the audio's (a volume the user set is theirs: a scene's does not change it)
	for ( const auto& [ key, volume ] : metadata.volumes ) {
		if ( uf::settings::changed( "engine.audio.volumes." + key ) ) continue;
	#if UF_AUDIO_MAPPED_VOLUMES
		uf::audio::volumes[key] = volume;
	#else
		if ( key == "bgm" ) uf::audio::volumes::bgm = volume;
		else if ( key == "sfx" ) uf::audio::volumes::sfx = volume;
		else if ( key == "voice" ) uf::audio::volumes::voice = volume;
	#endif
	}
	if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) metadata.shader.parameters[metadata.shader.time] = uf::physics::time::current;
	// what the view is drawn at (an upscaler's preset over it is the backend's)
	if ( self.hasComponent<pod::SceneView>() && self.getComponent<pod::SceneView>().id ) uf::renderer::setScale( self.getComponent<pod::SceneView>().id, metadata.framebuffer.scale );

	if ( metadata.shader.init3D ) this->callHook("engine:Init3D.%UID%");

	// lock control
	{
		pod::payloads::windowMouseCursorVisibility payload;
		payload.mouse.visible = false;
		::lastCursorVisible = false;
		uf::hooks.call("window:Mouse.CursorVisibility", payload);
		uf::hooks.call("window:Mouse.Lock");
	}

	::skyBox( self, metadata );

	// what its entities' descriptions say that nothing claims, kept once it has started (dev builds) and said when engine.debug.properties.unclaimed says;
	// what they hold as JSON, said when engine.debug.properties.heap says
	uf::io::atStart( self, []( uf::Entity& scene ) { uf::property::reportUnclaimed( scene ); } );
}
namespace {
	// what tick does, a part at a time
	void accumulateFrames( ext::ExtSceneBehavior::Metadata& metadata ) {
		++metadata.shader.frameAccumulate;
		if ( !metadata.shader.frameAccumulateReset && metadata.shader.frameAccumulateLimit && metadata.shader.frameAccumulate > metadata.shader.frameAccumulateLimit ) {
			metadata.shader.frameAccumulateReset = true;
		}
		if ( metadata.shader.frameAccumulateReset ) {
			metadata.shader.frameAccumulate = 0;
			metadata.shader.frameAccumulateReset = false;
		}
	}

	void playLagSound( uf::Object& self ) {
		static bool lagged = false;
		/* funi sound */ if ( lagged || uf::time::current - uf::time::previous > 5 ) {
			lagged = true;
			auto& controller = this->getController().as<uf::Object>();
			if ( controller.getUid() != this->getUid() ) {
				lagged = false;
				ext::json::Value payload;
				payload["filename"] = "/ui/pl_drown1.ogg";
				payload["volume"] = "sfx";
				payload["spatial"] = true;
				controller.queueHook("sound:Emit.%UID%", payload);
			}
		}
	}

	void printWorldTree() {
		TIMER(1, uf::inputs::kbm::states::U || uf::scene::printTaskCalls )
		{
			/*
			std::function<void(uf::Entity*, int)> filter = []( uf::Entity* entity, int indent ) {
				for ( int i = 0; i < indent; ++i ) uf::iostream << "\t";
				uf::iostream << uf::string::toString(entity->as<uf::Object>()) << " ";
				if ( entity->hasComponent<pod::Transform<>>() ) {
					pod::Transform<> t = uf::transform::flatten(entity->getComponent<pod::Transform<>>());
					uf::iostream << uf::string::toString(t.position) << " " << uf::string::toString(t.orientation);
				}
				uf::iostream << "\n";
			};
			for ( uf::Scene* scene : uf::scene::scenes ) {
				if ( !scene ) continue;
				uf::iostream << "Scene: " << scene->getName() << ": " << scene << "\n";
				scene->process(filter, 1);
			}
			*/

			for ( uf::Scene* scene : uf::scene::scenes ) {
				if ( !scene ) continue;
				uf::iostream << FMT_FORMAT("Scene: {}\n", uf::string::toString( *scene ));
				scene->process([]( uf::Entity* entity, int depth ) {
					uf::stl::string indent = ""; for ( auto i = 1; i < depth; ++i ) indent += "\t";
					uf::stl::string location = "";
					
					if ( entity->hasComponent<pod::Transform<>>() ) {
						pod::Transform<> t = uf::transform::flatten(entity->getComponent<pod::Transform<>>());
						location = uf::string::toString( t.position ) + " " + uf::string::toString( t.orientation );
					}

					uf::iostream << FMT_FORMAT("{} {} {}\n", indent, uf::string::toString( *entity ), location );
				}, 1);
			}
		}
	}

	void takeScreenshot() {
		TIMER(1, uf::inputs::kbm::states::F11 ) {
			auto image = uf::renderer::screenshot( uf::renderer::Capture::SWAPCHAIN );
			if ( image.getPixels().empty() ) return;

			std::time_t t = std::time(nullptr);
			const uf::stl::string filename = FMT_FORMAT("user://screenshots/{:%Y-%m-%d_%H-%M-%S}.png", ::fmt::localtime(t));
			image.save(filename);
			UF_MSG_DEBUG_IN(Render, "Screenshot saved to {}", filename);
		}
	}

#if UF_USE_OPENAL
	void updateSoundListener( uf::Object& self ) {
			auto& controller = this->getController();
			// copy
			pod::Transform<> transform = controller.getComponent<pod::Transform<>>();
			if ( controller.hasComponent<uf::Camera>() ) {
				auto& camera = controller.getComponent<uf::Camera>();
				transform = camera.getTransform();
			/*
				transform.position += camera.getTransform().position;
				transform = uf::transform::reorient( transform );
			*/
			}
			transform = uf::transform::flatten( transform );		
			uf::audio::listener( transform );
	}
#endif

#if !UF_ENV_DREAMCAST
	void regainControl( uf::Object& self ) {
			// change-driven, like the real window backends broadcast focus/resize:
			// only announce when the desired visibility actually flips, not every frame
			pod::payloads::windowMouseCursorVisibility payload;
			payload.mouse.visible = uf::gui::modal() || uf::editor::editing();
			if ( payload.mouse.visible != ::lastCursorVisible ) {
				::lastCursorVisible = payload.mouse.visible;
				if ( !payload.mouse.visible ) uf::hooks.call("window:Mouse.Lock");
				uf::hooks.call("window:Mouse.CursorVisibility", payload);
			}
	}
#endif

	// the graph's images the view draws with: by kind, in the order the materials' texture indices count in, and where the map's own sky is among the cubes (-1: the view's)
	void feedImages( uf::Object& self ) {
		if ( !this->hasComponent<pod::SceneView>() || !this->getComponent<pod::SceneView>().id ) return;
		auto& storage = uf::graph::getStorage( *this );
		static thread_local uf::stl::vector<uf::renderer::TextureId> flat, cubes;
		flat.clear(); cubes.clear();
		uf::stl::string skyKey; { std::lock_guard<std::mutex> lock( *storage.mutex ); skyKey = storage.scenery.sky; }
		int32_t sky = -1;
		for ( auto& key : storage.images.keys ) {
			auto& image = storage.images.map[key];
			if ( image.kind == uf::renderer::TextureKind::FLAT ) flat.emplace_back( image.texture );
			else if ( image.kind == uf::renderer::TextureKind::CUBE ) {
				if ( !skyKey.empty() && key == skyKey && image.texture ) sky = (int32_t) cubes.size();
				cubes.emplace_back( image.texture );
			}
		}
		uf::renderer::setImages( storage.scene, flat, cubes, sky );
	}

	struct SceneLight {
		uf::Entity* entity = NULL;
		pod::Vector3f position = {0,0,0};
		float range = 0.0f;
		pod::Vector3f color = {0,0,0};
		float intensity = 0.0f;
		float distance = 0;
		float bias = 0;
		int32_t type = 0;
		bool shadows = false;
		bool global = false;
		// a spot: where it points (world space) and its cone's cosines (-1: no cone)
		pod::Vector3f direction = {0,0,1};
		float cosOuter = -1.0f;
		float cosInner = -1.0f;
		float exponent = 1.0f;
		float spread = 0.0f; // (a sun's, radians)
		float attenuation[3] = { 0.0f, 0.0f, 0.0f }; // (Source's falloff of a point or a spot, or none)
		bool map = false; // it has a shadow map (shadows: it is read this frame)
		bool casts = false; // it casts shadows a renderer with no maps draws its own way (pod::Light::CASTS)
		bool due = false; // its map is drawn this frame
	};
	struct SceneLights {
		uf::stl::vector<SceneLight> entities;
	};

	// the lights of the scene in the order of its graph, with what the shadow maps of the images already in the graph leave for them
	void gatherSceneLights( uf::Object& self, pod::Graph::Storage& storage, SceneLights& lights ) {
		auto graph = this->getGraph();
		auto& controller = this->getController();
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities; entities.reserve(graph.size() / 2);

		storage.lights.clear(); storage.lights.reserve(metadata.light.max);

		// The lights of the scene graph, in its order: they were found by walking the whole graph (every entity, a component lookup each) every frame to get at a couple of hundred.
		// The list is made again when the scene graph is a new snapshot or a light is made or destroyed.
		struct LightList {
			std::optional<decltype(graph)> snapshot;
			size_t revision = (size_t) -1;
			uf::stl::vector<uf::Entity*> lights;
		};
		static thread_local LightList lightList;
		if ( !lightList.snapshot || &lightList.snapshot->get() != &graph.get() || lightList.revision != ext::LightBehavior::revision.load() ) {
			lightList.revision = ext::LightBehavior::revision.load();
			lightList.snapshot.emplace( graph );
			lightList.lights.clear();
			for ( auto entity : graph ) if ( entity->hasComponent<ext::LightBehavior::Metadata>() ) lightList.lights.emplace_back( entity );
		}
		for ( auto entity : lightList.lights ) {
			// ignore this scene, our controller, and anything that isn't actually a light
			if ( entity == this || entity == &controller || !entity->hasComponent<ext::LightBehavior::Metadata>() ) continue;
			auto& metadata = entity->getComponent<ext::LightBehavior::Metadata>();
			// (a light that is off is still in the buffer, with none: a light is the place in the buffer it has, which the masks of the grid are of: when a style turns one off the ones after it are not another)
			auto flatten = uf::transform::flatten( entity->getComponent<pod::Transform<>>() );
			const float lit = metadata.power * metadata.level; // (its power as it is lit now: switched, patterned)
			SceneLight& info = entities.emplace_back(SceneLight{
				.entity = entity,
				.position = flatten.position,
				.range = MAX(metadata.radius.x, metadata.radius.y),
				.color = metadata.color,
				.intensity = lit,
				.distance = uf::vector::magnitude( uf::vector::subtract( flatten.position, controllerTransform.position ) ),
				.bias = metadata.bias,
				.type = metadata.dynamic ? -metadata.type : metadata.type, // (one that moves: negative)
				.shadows = metadata.cast && metadata.map.enabled && lit > 0,
				.global = metadata.global,
				.map = metadata.map.enabled,
				.casts = metadata.cast && lit > 0 && !uf::renderer::caps().shadows,
			});
			// a spot lights a cone about its axis, which is its own forward (the way its shadow map looks); the rest light all around
			if ( std::abs(metadata.type) == 2 ) {
				constexpr float DEG_TO_RAD = 3.14159265358979f / 180.0f;
				const float outer = std::clamp( metadata.coneOuter, 0.01f, 180.0f );
				const float inner = std::clamp( metadata.coneInner, 0.0f, outer );
				info.direction = uf::vector::normalize( uf::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
				info.cosOuter = outer >= 180.0f ? -1.0f : std::cos( outer * DEG_TO_RAD );
				info.cosInner = std::cos( inner * DEG_TO_RAD );
				info.exponent = metadata.coneExponent;
			}
			info.spread = std::clamp( metadata.spread, 0.0f, 45.0f ) * 3.14159265358979f / 180.0f;
			for ( size_t i = 0; i < 3; ++i ) info.attenuation[i] = metadata.attenuation[i];
			// a sun: its light travels along its forward
			if ( std::abs(metadata.type) == 4 ) {
				info.direction = uf::vector::normalize( uf::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
			}
		}
		// The lights are in the buffer in the order of what they are and where, and not of the order that they came in (the graph's, which is the order that the entities were made in, and that is not the same twice): the masks of the
		// grid are of the place of each light in the buffer, and are kept from one run to the next. The lights that move, which the masks leave alone, come last, so that what comes and goes of them is not a place that any other has.
		std::stable_sort( entities.begin(), entities.end(), []( const SceneLight& a, const SceneLight& b ) {
			const bool movesA = a.type <= 0, movesB = b.type <= 0;
			if ( movesA != movesB ) return movesB;
			const float ka[] = { (float) a.type, a.position.x, a.position.y, a.position.z, a.direction.x, a.direction.y, a.direction.z, a.range, a.cosOuter };
			const float kb[] = { (float) b.type, b.position.x, b.position.y, b.position.z, b.direction.x, b.direction.y, b.direction.z, b.range, b.cosOuter };
			return std::lexicographical_compare( std::begin( ka ), std::end( ka ), std::begin( kb ), std::end( kb ) );
		});
	}

	// how many frames a shadow map that changed may wait for the nearer ones to be drawn first (see ext::LightBehavior::chooseRedraws)
	constexpr uint64_t SHADOW_STARVE_FRAMES = 30;

	// the closest lights come first, and only so many of them keep their shadow maps (the ones that are in range are switched on)
	void chooseShadowedLights( uf::Object& self, SceneLights& lights ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities;
		uf::stl::vector<size_t> indices(entities.size());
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

		// the lights that keep a shadow map and are drawn as they come in range
		uf::stl::vector<size_t> updates;
		for ( auto idx : indices ) {
			auto& info = entities[idx];
			if ( !info.shadows ) continue;
			// outside of top-k, disable
			if ( shadowCount-- <= 0 ) info.shadows = false;
			else if ( info.entity->getComponent<ext::LightBehavior::Metadata>().renderer.mode == "in-range" ) updates.emplace_back( idx );
		}
		// the rest are drawn when their own way says (one at a time, once, ...)
		for ( auto& info : entities ) {
			if ( !info.map ) continue;
			auto& lightMetadata = info.entity->getComponent<ext::LightBehavior::Metadata>();
			if ( lightMetadata.renderer.mode == "in-range" ) continue;
			info.due = ext::LightBehavior::scheduled( *info.entity );
			if ( info.due ) lightMetadata.drawn.frame = std::max<size_t>( uf::time::frame, 1 ); // (when it was last asked for, as the in-range ones': the baker waits on it)
		}
		// A map is drawn again when what it holds could be different: it never was, the light moved (or, for a sun, its cascades followed the eye by a texel), something that is drawn changed in the reach of the light (an object moved
		// there, or came or went, see `changed` of the graph's storage), or `refresh` frames have gone by (for whatever is not seen). As many of those are drawn in a frame as `update` says, the ones that never were first (until it is
		// drawn its light has no shadow) and then the ones that have gone the longest without; one whose map is as it was costs nothing, where each was drawn again every frame for the nearest few and never for the others
		auto& storage = uf::graph::getStorage( *this );
		auto& scene = uf::scene::getCurrentScene();
		const pod::Vector3f eye = uf::transform::flatten( scene.getCamera( scene.getController() ).getTransform() ).position;
		const size_t now = uf::time::frame;
		uf::stl::vector<ext::LightBehavior::ShadowCandidate> candidates;
		for ( auto idx : updates ) {
			auto& info = entities[idx];
			auto& lightMetadata = info.entity->getComponent<ext::LightBehavior::Metadata>();
			const bool sun = std::abs(info.type) == 4;
			// where the light is, and where it points (what its cone and its box are made of)
			uint64_t key = uf::algo::fnv_constants<uint64_t>::basis;
			for ( const float value : { info.position.x, info.position.y, info.position.z, info.direction.x, info.direction.y, info.direction.z, info.range, info.cosOuter } ) key = uf::algo::fnv1a<uint64_t>( value, key );
			// what the map reaches: the light's range, and a sun's the cascades about the eye
			pod::Vector4f reach = { info.position.x, info.position.y, info.position.z, info.range };
			if ( sun ) {
				const auto& cascades = lightMetadata.cascades;
				const pod::AABB world = ext::LightBehavior::bakesTheWorld( *info.entity );
				const bool whole = world.min.x <= world.max.x;
				key = uf::algo::fnv1a<uint64_t>( ext::LightBehavior::cascadeKey( cascades, uf::transform::flatten( info.entity->getComponent<pod::Transform<>>() ).orientation, eye, lightMetadata.map.size.x, whole ? &world : NULL ), key );
				reach = { eye.x, eye.y, eye.z, cascades.empty() ? 1.0e9f : cascades.back() * 1.02f + std::max( cascades.back() * 2.0f, 80.0f ) };
				if ( whole ) {
					const pod::Vector3f centre = ( world.min + world.max ) * 0.5f;
					reach = { centre.x, centre.y, centre.z, uf::vector::norm( world.max - world.min ) * 0.5f };
				}
			}
			auto& drawn = lightMetadata.drawn;
			const bool never = drawn.frame == 0; // (asked for: the backend draws what it is asked for, if not that frame then the next)
			if ( !metadata.shadow.cache || never || drawn.key != key || ( metadata.shadow.refresh > 0 && now - drawn.frame >= metadata.shadow.refresh ) || uf::renderer::changedWithin( storage.scene, reach ) ) drawn.dirty = true;
			// (with the cache off every map is drawn every frame, the nearest first, as it was)
			candidates.emplace_back( ext::LightBehavior::ShadowCandidate{ idx, never, drawn.dirty, metadata.shadow.cache ? uint64_t( drawn.frame ) : 0ull } );
			drawn.key = key;
		}
		for ( auto idx : ext::LightBehavior::chooseRedraws( candidates, shadowUpdateThreshold > 0 ? size_t( shadowUpdateThreshold ) : 0, now, SHADOW_STARVE_FRAMES ) ) {
			ext::LightBehavior::updateViews( *entities[idx].entity ); // (the map is of the light where it is now)
			entities[idx].due = true;
			auto& drawn = entities[idx].entity->getComponent<ext::LightBehavior::Metadata>().drawn;
			drawn.frame = std::max<size_t>( now, 1 );
			drawn.dirty = false;
		}
		// (a map that has not been drawn and is not about to be is not read: the backend's to say, as it fills in where they are)
	}

	// the light buffer: every light, and the shadow maps they ended up with (the backend's: it answers where they are)
	void fillLightBuffer( uf::Object& self, pod::Graph::Storage& storage, SceneLights& lights ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities;
		constexpr uint32_t MODE_SPLIT = 0;
		// (the cap is of the lights that give light: the ones that are off are in the buffer too, up to what the shaders list for a tile)
		size_t active = 0;
		const auto room = [&]( float power ) { return storage.lights.size() < 256 && ( power <= 0.0f || active < metadata.light.max ); };
		uf::stl::vector<uf::renderer::Shadow> shadows;

		for ( uint32_t i = 0; i < entities.size(); ++i ) {
			auto& info = entities[i];
			uf::Entity* entity = info.entity;
			auto& lightMetadata = entity->getComponent<ext::LightBehavior::Metadata>();
			auto& lightCamera = entity->getComponent<uf::Camera>();
			const uint32_t views = info.map ? lightMetadata.map.views : 1;
			// a point light's 6 read as one entry, a cube (or, deprecated, as 6 2D maps); otherwise an entry a view
			const uint32_t typeMap = info.map && metadata.shadow.typeMap > MODE_SPLIT && views == 6 ? metadata.shadow.typeMap : MODE_SPLIT;
			const size_t first = storage.lights.size();

			if ( info.map ) lightMetadata.renderer.rendered = true;
			if ( room( info.intensity ) ) {
				if ( typeMap > MODE_SPLIT ) {
					if ( info.intensity > 0.0f ) ++active;
					storage.lights.emplace_back(pod::Light{
						.view = lightCamera.getView(0),
						.projection = lightCamera.getProjection(0),
						.position = info.position,
						.range = info.range,
						.color = info.color,
						.intensity = info.intensity,
						.type = info.type,
						.typeMap = (int32_t) typeMap,
						.indexMap = -1,
						.depthBias = info.bias,
						.direction = info.direction,
						.cosOuter = info.cosOuter,
						.cosInner = info.cosInner,
						.exponent = info.exponent,
						.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
					});
				} else {
					// a sun with a shadow map for each of its cascades has an entry for each of them: each one lights the points between its distance and the next one's (the last, all the rest)
					const uf::stl::vector<float>* cascades = info.map && std::abs(info.type) == 4 && views > 1 ? &lightMetadata.cascades : nullptr;
					for ( size_t view = 0; view < views; ++view ) {
						if ( !room( info.intensity ) ) break;
						const float cascadeNear = cascades && view > 0 && view - 1 < cascades->size() ? (*cascades)[view - 1] : 0.0f;
						const float cascadeFar = !cascades ? 0.0f : ( view + 1 < views && view < cascades->size() ? (*cascades)[view] : 1.0e9f );

						if ( info.intensity > 0.0f ) ++active;
						storage.lights.emplace_back(pod::Light{
							.view = info.map ? lightCamera.getView(view) : uf::matrix::identity(),
							.projection = info.map ? lightCamera.getProjection(view) : uf::matrix::identity(),
							.position = info.position,
							.range = info.range,
							.color = info.color,
							.intensity = info.intensity,
							.type = info.type,
							.typeMap = 0,
							.indexMap = info.casts ? pod::Light::CASTS : -1,
							.depthBias = info.bias,
							.direction = info.direction,
							.cosOuter = info.cosOuter,
							.cosInner = info.cosInner,
							.exponent = info.exponent,
							.cascadeNear = cascadeNear,
							.cascadeFar = cascadeFar,
							.spread = info.spread,
							.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
						});
					}
				}
			}
			// its map, read through the entries it got if it casts a shadow this frame
			if ( !info.map ) continue;
			auto& shadow = shadows.emplace_back( uf::renderer::Shadow{
				.owner = entity->getUid(),
				.light = (uint32_t) first,
				.count = info.shadows ? (uint32_t) ( storage.lights.size() - first ) : 0u,
				.typeMap = typeMap,
				.size = lightMetadata.map.size,
				.bias = { lightMetadata.map.constant, lightMetadata.map.slope, lightMetadata.map.clamp },
				.due = info.due,
			} );
			for ( uint32_t view = 0; view < views; ++view ) shadow.views.emplace_back( uf::renderer::Eye{ lightCamera.getView(view), lightCamera.getProjection(view) } );
		}

		// null-terminator
		storage.lights.emplace_back(pod::Light{});
		if ( uf::renderer::caps().shadows && this->hasComponent<pod::SceneView>() && this->getComponent<pod::SceneView>().id ) {
			uf::renderer::setShadows( this->getComponent<pod::SceneView>().id, shadows );
			// (the last entry is the terminator)
			for ( auto& shadow : shadows ) for ( uint32_t i = 0; i < shadow.count && shadow.light + i + 1 < storage.lights.size(); ++i )
				storage.lights[shadow.light + i].indexMap = shadow.map >= 0 ? shadow.map + ( shadow.typeMap == MODE_SPLIT ? (int32_t) i : 0 ) : -1;
		}

		uf::renderer::uploadArray( storage.scene, uf::renderer::SceneArray::LIGHTS, (const void*) storage.lights.data(), storage.lights.size() * sizeof(pod::Light) );
	#if !UF_ENV_DREAMCAST
		// (what the field is lit by: when the lights are not the ones of the frame before, whatever order they came in, it is looked at again, see uf::gi::fieldIdle)
		{
			static uint64_t before = 0;
			uf::gi::setLightEpoch( uf::gi::lightEpoch( storage.lights.data(), storage.lights.size() ) ); // (what the masks of the grid are made for: the lights that do not move, and where they are in the buffer)
			uf::gi::wantLightWords( storage.lights.size() ); // (and how many lights they are to have room for: the graph's tick makes the buffer bigger when it has not)
			const uint64_t now = uf::gi::lightsHash( storage.lights.data(), storage.lights.size() );
			if ( now != before ) { before = now; uf::gi::fieldTouched(); }
		}
	#endif
	}


	void updateLights( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		if ( uf::renderer::caps().lights ) { // (a backend that lights with none has no light buffer)
			auto& storage = uf::graph::getStorage( *this );
			SceneLights lights;
			gatherSceneLights( self, storage, lights );
			chooseShadowedLights( self, lights );
			fillLightBuffer( self, storage, lights );
		}
	}

	// what the renderer's view sees and how it is shaded, a frame's worth (the backend writes its passes' uniforms from it)
	void feedView( uf::Object& self, ext::ExtSceneBehavior::Metadata& metadata ) {
		if ( !this->hasComponent<pod::SceneView>() ) return;
		const auto id = this->getComponent<pod::SceneView>().id;
		if ( !id ) return;
		// what it draws: the scene's graph, its time
		{
			auto& storage = uf::graph::getStorage( *this );
			uf::renderer::setScene( id, storage.scene );
			const float time[4] = { float( uf::physics::time::current ), uf::physics::time::delta, float( uf::time::frame & 0xFFFFFF ), 0.0f };
			uf::renderer::uploadArray( storage.scene, uf::renderer::SceneArray::TIME, (const void*) time, sizeof( time ) );
		}
		auto& camera = this->getCamera( this->getController() );

		uf::renderer::Camera eyes;
		eyes.count = 2;
		for ( auto i = 0; i < 2; ++i ) {
			eyes.eyes[i] = { camera.getView( i ), camera.getProjection( i ) };
			eyes.sky[i] = camera.getView( i + 2 < uf::camera::maxViews ? i + 2 : i ); // (the sky's camera's views are after the eyes')
		}
		eyes.position = camera.getEye( 0 );

		// the frames accumulated start again when the view moved (the backend's, too, in setCamera)
		static uf::stl::unordered_map<size_t, pod::Matrix4f> lastViews;
		auto& lastView = lastViews[this->getUid()];
		if ( !uf::matrix::equals( eyes.eyes[0].view, lastView, 0.0001f ) ) {
			lastView = eyes.eyes[0].view;
			metadata.shader.frameAccumulateReset = true;
		}

		uf::renderer::ViewSettings settings;
		settings.ambient = metadata.light.ambient;
		settings.exposure = metadata.light.exposure;
		settings.gamma = metadata.light.gamma;
		settings.fog.color = metadata.fog.color;
		settings.fog.stepScale = metadata.fog.stepScale;
		settings.fog.offset = metadata.fog.density.offset * (float) metadata.fog.density.timescale * (float) uf::physics::time::current;
		settings.fog.densityScale = metadata.fog.density.scale;
		settings.fog.range = metadata.fog.range;
		settings.fog.densityThreshold = metadata.fog.density.threshold;
		settings.fog.densityMultiplier = metadata.fog.density.multiplier;
		settings.fog.absorption = metadata.fog.absorbtion;
		// (by distance: the scene's own, else its graph's)
		if ( metadata.fog.distance.z > 0.0f ) { settings.fog.distance = metadata.fog.distance; settings.fog.distanceColor = metadata.fog.distanceColor; }
		else {
			auto& storage = uf::graph::getStorage( *this );
			std::lock_guard<std::mutex> lock( *storage.mutex );
			settings.fog.distance = storage.scenery.fog.distance; settings.fog.distanceColor = storage.scenery.fog.color;
		}
		{
			// the water the eye is under: what the whole of the view is seen through
			pod::Medium water;
			if ( uf::physics::waterAt( uf::physics::getWorld(), eyes.position, water, 0.3f ) ) {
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
		settings.bloom = { metadata.bloom.threshold, metadata.bloom.smoothness, metadata.bloom.size };
		settings.dof = { metadata.dof.distance, metadata.dof.range, metadata.dof.maxCoc, metadata.dof.speed, metadata.dof.autofocus };
		settings.rt = metadata.rt;
		metadata.rt.rebuild = false; // (once: the view keeps it until it is done)
	#if !UF_ENV_DREAMCAST
		// (all ones for a while after the grid of the static world is made, see uf::gi::warmFrames)
		if ( uf::gi::warmFrames > 0 ) { --uf::gi::warmFrames; settings.frame = 0xFFFFFFFFu; }
	#endif
		// (the scale of a map's 3D sky, its camera's, for the depth of field)
		{
			auto* entity = ext::SkyCameraBehavior::of( *this );
			settings.skyScale = entity ? entity->getComponent<ext::SkyCameraBehavior::Metadata>().scale : 0.0f;
		}
		uf::renderer::setSettings( id, settings );
	#if !UF_ENV_DREAMCAST
		// what the GI makes of the frame: what moves as shapes, and whether the field and what moves are still (a warm-up: every pass)
		if ( uf::renderer::caps().gi ) {
			static_assert( uf::renderer::ViewGI::PROXIES == uf::gi::PROXIES );
			const bool warm = settings.frame == 0xFFFFFFFFu;
			uf::renderer::ViewGI gi;
			gi.count = uf::gi::gatherProxies( gi.center, gi.extent, gi.rotation, gi.albedo, uf::gi::PROXIES, eyes.position );
			gi.dynamicFrozen = uf::gi::dynamicFrozen( eyes.position, warm );
			gi.lightEpoch = uf::gi::lightMasksOn() ? uf::gi::currentLightEpoch() : 0u;
			// (what the passes that make the field read of the frame beyond the buffers: the shapes of the bodies, and the ambient light that every surface is lit by)
			uint64_t inputs = uf::gi::proxiesHash( gi.center, gi.extent, gi.rotation, gi.albedo, gi.count );
			inputs = uf::algo::fnv1a<uint64_t>( settings.ambient, inputs );
			for ( const uint32_t word : { uint32_t( settings.lightmaps ), uint32_t( settings.maxShadows ), uint32_t( settings.shadowSamples ) } ) inputs = uf::algo::fnv1a<uint64_t>( word, inputs );
			gi.fieldIdle = uf::gi::fieldIdle( inputs, warm );
			uf::renderer::setGI( id, gi );
		}
	#endif
		uf::renderer::setCamera( id, eyes );
	}
}

void ext::ExtSceneBehavior::tick( uf::Object& self ) {
	uf::asset::processQueue();
	uf::asset::processIO();
	
	auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
	uf::hooks.call("game:Frame.Start");

	accumulateFrames( metadata );
	playLagSound( self );
//	uf::renderer::states::frameAccumulate = metadata.shader.frameAccumulate;
//	uf::renderer::states::frameAccumulateReset = metadata.shader.frameAccumulateReset;
	printWorldTree();
	takeScreenshot();
#if UF_USE_OPENAL
	updateSoundListener( self );
#endif
#if !UF_ENV_DREAMCAST
	regainControl( self );
#endif
	if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) {
		metadata.shader.parameters[metadata.shader.time] = uf::physics::time::current;
	}
	feedImages( self );
	updateLights( self );

	feedView( self, metadata );
}
void ext::ExtSceneBehavior::render( uf::Object& self ) {}
void ext::ExtSceneBehavior::destroy( uf::Object& self ) {
	if ( this->hasComponent<pod::SceneView>() ) {
		auto& view = this->getComponent<pod::SceneView>();
		uf::renderer::destroyView( view.id ); // (if its unload did not)
		uf::renderer::destroyTexture( view.sky );
		view.id = 0; view.sky = 0;
	}
}
#undef this

const uf::property::Table& ext::ExtSceneBehavior::Metadata::properties() {
	using Self = ext::ExtSceneBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "scene", {
		UF_PROPERTY( light.enabled, "light.enabled", "lighting on" ),
		UF_PROPERTY( light.max, "light.max", "max lights (256 per tile)" ).range( 0, 256 ),
		UF_PROPERTY( light.ambient, "light.ambient", "ambient light" ),
		UF_PROPERTY( light.exposure, "light.exposure", "exposure" ).min( 0 ),
		UF_PROPERTY( light.gamma, "light.gamma", "gamma" ).min( 0 ),
		UF_PROPERTY( light.useLightmaps, "light.lightmaps", "draw lightmaps" ),
		UF_PROPERTY( bloom.threshold, "light.bloom.threshold", "bloom threshold" ),
		UF_PROPERTY( bloom.smoothness, "light.bloom.smoothness", "bloom falloff" ).min( 0 ),
		UF_PROPERTY( bloom.size, "light.bloom.size", "bloom width, texels" ).range( 1, 32 ),
		UF_PROPERTY( dof.distance, "light.dof.distance", "focus distance, metres" ).min( 0 ),
		UF_PROPERTY( dof.range, "light.dof.range", "focus range, metres" ).min( 0 ),
		UF_PROPERTY( dof.maxCoc, "light.dof.maxCoc", "max blur (circle of confusion)" ).min( 0 ),
		UF_PROPERTY( dof.autofocus, "light.dof.autofocus", "focus on what is looked at" ),
		UF_PROPERTY( dof.speed, "light.dof.speed", "focus speed" ).min( 0 ),
		UF_PROPERTY( shadow.enabled, "light.shadows.enabled", "lights cast shadows" ),
		UF_PROPERTY( shadow.samples, "light.shadows.samples", "shadow taps" ).min( 0 ),
		UF_PROPERTY( shadow.max, "light.shadows.max", "max shadow maps" ).min( 0 ),
		UF_PROPERTY( shadow.update, "light.shadows.update", "changed shadow maps drawn per frame" ),
		UF_PROPERTY( shadow.refresh, "light.shadows.refresh", "forced redraw interval, frames; 0 = never" ),
		UF_PROPERTY( shadow.cache, "light.shadows.cache", "skip unchanged shadow maps" ),
		UF_PROPERTY( shadow.typeMap, "light.shadows.map type", "shadow map type" ),
		UF_PROPERTY( fog.color, "light.fog.color", "volume fog colour" ),
		UF_PROPERTY( fog.stepScale, "light.fog.step scale", "volume fog step" ),
		UF_PROPERTY( fog.absorbtion, "light.fog.absorbtion", "volume fog absorption" ),
		UF_PROPERTY( fog.range, "light.fog.range", "volume fog near and far" ),
		UF_PROPERTY( fog.density.offset, "light.fog.density.offset", "fog noise offset over time" ),
		UF_PROPERTY( fog.density.timescale, "light.fog.density.timescale", "fog noise speed" ),
		UF_PROPERTY( fog.density.threshold, "light.fog.density.threshold", "fog noise cutoff" ),
		UF_PROPERTY( fog.density.multiplier, "light.fog.density.multiplier", "fog density" ),
		UF_PROPERTY( fog.density.scale, "light.fog.density.scale", "fog noise size" ),
		UF_PROPERTY( fog.distance.x, "light.fog.distance.from", "distance fog start, metres" ),
		UF_PROPERTY( fog.distance.y, "light.fog.distance.to", "distance fog end, metres" ),
		UF_PROPERTY( fog.distance.z, "light.fog.distance.most", "distance fog max; 0 = the graph's" ).range( 0, 1 ),
		UF_PROPERTY( fog.distanceColor, "light.fog.distance.color", "distance fog colour" ),
		UF_PROPERTY( sky.box.filename, "sky.box.filename", "skybox faces (%d: front, back, up, down, right, left)" ).effects( SKY ),
		UF_PROPERTY( shader.mode, "system.renderer.shader.mode", "debug shading mode" ),
		UF_PROPERTY( shader.scalar, "system.renderer.shader.scalar", "shading mode scalar" ),
		UF_PROPERTY( shader.parameters, "system.renderer.shader.parameters", "shading mode parameters" ),
		UF_PROPERTY( shader.time, "system.renderer.shader.time", "time parameter index; -1 = none" ).range( -1, 3 ),
		UF_PROPERTY( shader.frameAccumulateLimit, "system.renderer.shader.frame accumulate limit", "max accumulated frames; 0 = unlimited" ),
		UF_PROPERTY( shader.init3D, "system.renderer.shader.init 3D", "make the 3D view" ),
		UF_PROPERTY( framebuffer.scale, "system.renderer.scale", "render scale of the window" ).range( 0.1, 4 ).effects( SCALE ),
		UF_PROPERTY( clearValues, "system.renderer.clear values", "attachment clear values" ),
		UF_PROPERTY( rt.maxDistance, "rt.maxDistance", "max ray distance" ),
		UF_PROPERTY( rt.lightClearance, "rt.lightClearance", "ray start offset from lights" ),
		UF_PROPERTY( rt.tail, "rt.tail", "path tracer tail" ),
		UF_PROPERTY( rt.extrapolate, "rt.extrapolate", "path tracer extrapolation" ),
		UF_PROPERTY( rt.field, "rt.field", "path tracer field" ),
		UF_PROPERTY( rt.lagFrom, "rt.lagFrom", "history lag from" ),
		UF_PROPERTY( rt.lagOver, "rt.lagOver", "history lag over" ),
		UF_PROPERTY( rt.lagKeeps, "rt.lagKeeps", "history lag kept" ),
		UF_PROPERTY( rt.lightShare, "rt.lightShare", "lights' share of samples" ),
		UF_PROPERTY( rt.tailGrid, "rt.tailGrid", "tail grid" ),
		UF_PROPERTY( rt.calibrate, "rt.calibrate", "calibration frames" ),
		UF_PROPERTY( rt.split, "rt.split", "path tracer split" ),
		UF_PROPERTY( rt.sparse, "rt.sparse", "path tracer sparseness" ),
		UF_PROPERTY( rt.checker, "rt.checker", "path tracer checkerboard" ),
		UF_PROPERTY( rt.fireflies, "rt.fireflies", "firefly threshold" ),
		UF_PROPERTY( rt.skyLight, "rt.skyLight", "sky light amount" ),
		UF_PROPERTY( rt.samples, "rt.samples", "paths per pixel per frame" ),
		UF_PROPERTY( rt.paths, "rt.paths", "path vertices" ),
		UF_PROPERTY( rt.temporal, "rt.temporal", "temporal filter" ),
		UF_PROPERTY( rt.bakedGI, "rt.bakedGI", "paths lit by baked GI" ),
		UF_PROPERTY( rt.accumulate, "rt.accumulate", "accumulate frames (reference)" ),
		UF_PROPERTY( rt.accumulateLimit, "rt.accumulateLimit", "max accumulated frames" ),
		UF_PROPERTY( rt.rebuild, "rt.rebuild", "rebuild the acceleration structure once" ),
		UF_PROPERTY( noise.seed, "noise.seed", "fog noise seed; -1 = process's" ).effects( VIEW ),
		UF_PROPERTY( noise.amplitude, "noise.amplitude", "fog noise amplitude" ).effects( VIEW ),
		UF_PROPERTY( noise.size, "noise.size", "fog noise size" ).effects( VIEW ),
		UF_PROPERTY( noise.coefficients, "noise.coefficients", "fog noise coefficients" ).effects( VIEW ),
		UF_PROPERTY( post, "post", "post passes; override the renderer's by name" ).effects( VIEW ),
		UF_PROPERTY( menus, "menus", "Gui per menu name; unset = /gui/<name>/main.json" ),
		UF_PROPERTY( volumes, "volumes", "audio volumes (bgm, sfx, voice); user's win" ),
		UF_PROPERTY( pvr.lighting, "pvr.lighting", "PVR lighting overrides" ).effects( VIEW ),
		UF_PROPERTY( pvr.shadows, "pvr.shadows", "PVR shadow overrides" ).effects( VIEW ),
		UF_PROPERTY( bake.resolution, "bake.resolution", "editor bake lightmap size, texels" ).range( 64, 8192 ),
		UF_PROPERTY( bake.samples, "bake.samples", "bake paths per texel (ray tracing)" ).min( 1 ),
		UF_PROPERTY( bake.bounces, "bake.bounces", "bake bounces; 0 = direct only" ).min( 0 ),
		UF_PROPERTY( bake.lights, "bake.lights", "max lights (and shadows) in a bake" ).range( 1, 8192 ),
	} );
	return table;
}
namespace {
	// post params: each a number, true/false, or a list of numbers
	const uf::property::Codec& postParamsCodec() {
		using P = uf::renderer::PostParams;
		static const uf::property::Codec codec = []{
			auto c = uf::property::codecOf<P>(); // its bytes and equality
			c.type = "params";
			c.read = []( void* f, const ext::json::Value& j ) {
				if ( !j.is_object() ) return false;
				const auto number = []( const ext::json::base_value& v, double& out ) { if ( v.is_boolean() ) out = v.get<bool>() ? 1.0 : 0.0; else if ( v.is_number() ) out = v.get<double>(); else return false; return true; };
				P read;
				for ( const auto& [ key, value ] : ( (const ext::json::base_value&) j ).items() ) {
					auto& values = read[key];
					double x;
					if ( number( value, x ) ) values = { x };
					else if ( value.is_array() ) { for ( const auto& v : value ) if ( number( v, x ) ) values.emplace_back( x ); }
					else return false;
				}
				*(P*) f = std::move( read );
				return true;
			};
			c.write = []( const void* f, ext::json::Value& j ) {
				j = ext::json::Value();
				for ( const auto& [ key, values ] : *(const P*) f ) {
					auto& at = j[key];
					if ( values.size() == 1 ) at = values[0];
					else { uf::property::emptyList( at ); for ( const auto v : values ) at.emplace_back( v ); }
				}
			};
			c.assign = []( void* f, const void* fallback, const ext::json::Value& j ) { if ( !j.is_null() ) return postParamsCodec().read( f, j ); *(P*) f = *(const P*) fallback; return true; };
			return c;
		}();
		return codec;
	}
}
const uf::property::Table& uf::renderer::Post::properties() {
	using Self = uf::renderer::Post;
	static const auto table = uf::property::table<Self>( "post", {
		UF_PROPERTY( name, "name", "name (overrides the renderer's pass)" ),
		UF_PROPERTY( shader, "shader", "compute shader; none = renderer's" ),
		UF_PROPERTY( stage, "stage", "stage: lit (pre-tonemap), final; none = renderer's" ),
		UF_PROPERTY( enabled, "enabled", "enabled; -1 = renderer's" ),
		[]{ auto p = UF_PROPERTY( params, "params", "shader parameters by name: number or list" ); p.codec = &::postParamsCodec(); return p; }(),
	} );
	return table;
}
namespace {
	// what a change of one makes again: its view's scale, its sky box (what its view is made with is taken when it is made again)
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::ExtSceneBehavior::Metadata>();
		if ( ( property.changes & ext::ExtSceneBehavior::SCALE ) && self.hasComponent<pod::SceneView>() && self.getComponent<pod::SceneView>().id ) uf::renderer::setScale( self.getComponent<pod::SceneView>().id, metadata.framebuffer.scale );
		if ( property.changes & ext::ExtSceneBehavior::SKY ) ::skyBox( self, metadata );
	}
	// older files: a "time" shader parameter is the time's; a distance fog without `most` is all of it
	void upgrade( ext::json::Value& out ) {
		if ( !out.is_object() ) return;
		if ( out.contains( "system" ) && out["system"].contains( "renderer" ) && out["system"]["renderer"].contains( "shader" ) && out["system"]["renderer"]["shader"].contains( "parameters" ) ) {
			auto& shader = out["system"]["renderer"]["shader"];
			auto& parameters = shader["parameters"];
			if ( parameters.is_array() ) for ( size_t i = 0; i < parameters.size() && i < 4; ++i ) if ( parameters[i].is_string() ) {
				if ( parameters[i].as<uf::stl::string>( "" ) == "time" ) shader["time"] = (int) i;
				parameters[i] = 0.0f;
			}
		}
		if ( out.contains( "light" ) && out["light"].is_object() && out["light"].contains( "fog" ) && out["light"]["fog"].is_object() && out["light"]["fog"].contains( "distance" ) ) {
			auto& distance = out["light"]["fog"]["distance"];
			if ( distance.is_object() && !distance.contains( "most" ) ) distance["most"] = 1.0f;
		}
	}
	// the scenes' lights as the settings say (engine.scenes.lights): a scene's `light.*` properties, what each is unless it says its own
	ext::ExtSceneBehavior::Metadata& lights() { static ext::ExtSceneBehavior::Metadata metadata; return metadata; }
	const uf::property::Table& lightsTable() { static const auto table = uf::property::under( ext::ExtSceneBehavior::Metadata::properties(), "light", "lights" ); return table; }
	static uf::StaticInitialization sceneProperties( []{
		uf::settings::add( { "engine.scenes.lights", &::lightsTable(), &::lights(), "", {} } );
		uf::property::bind<ext::ExtSceneBehavior::Metadata>( ::changed, ::upgrade );
		// (how its models are exported: the same table a graph's description is read by, at its `exporter`)
		uf::property::bind( uf::property::Binding{ &uf::graph::Exporter::properties(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<ext::ExtSceneBehavior::Metadata>() ? (void*) &entity.getComponent<ext::ExtSceneBehavior::Metadata>().exporter : nullptr; }, nullptr } );
	} );
}
