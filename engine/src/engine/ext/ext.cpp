#include <uf/engine/ext.h>
#include <uf/utils/tests/tests.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/window/window.h> // (DC_STATS: the Dreamcast's memory counts)
#include <uf/utils/debug/profile.h>

#include <fstream>
#include <regex>
#include <cstdlib>

#include <sys/stat.h>

#include <uf/utils/time/time.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/string/string.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/image/image.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/http/http.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/inputs.h>
#include <uf/spec/terminal/terminal.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/memory/string.h>

#include <uf/engine/entity/entity.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/demo/demo.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/io/vfs.h>

#include <uf/utils/math/physics.h>

#include <uf/ext/ext.h>
#include <uf/ext/openal/openal.h>
#include <uf/ext/freetype/freetype.h>
#include <uf/ext/discord/discord.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/ext/lucid/lucid.h>
#include <uf/ext/lua/lua.h>
#include <uf/ext/ultralight/ultralight.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/engine/editor/editor.h>
#include <uf/ext/vall_e/vall_e.h>
#include <uf/ext/volta/volta.h>
#include <uf/engine/gui/gui.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/text/world.h>
#include <uf/ext/valve/vpk.h>


bool uf::ready = false;
bool uf::headless = false; // set at launch from --headless (to-do: bind to config as well)
float uf::frameLimiter = 1.0f / 144.0f;
bool uf::paused = false;
uint32_t uf::stepBudget = 0;
bool uf::socketRequested = false;
uf::stl::string uf::socketPath = "";
uf::stl::string uf::rendererRequested = "";
uf::stl::vector<uf::stl::string> uf::arguments;
uf::Serializer uf::config;

namespace {
	struct {
		uf::stl::string input;
		std::ofstream output;

		struct {
			uf::stl::string output;
		} filenames;
	} io;

	struct {
		uf::Timer<> sys = uf::Timer<>(false);
		size_t frames = 0;
		float limiter = 1.0 / 144.0;
		struct {
			size_t frames = 0;
			float time = 0;
		} total;
	} times;

	struct {
		struct {
			struct {
				bool announce;
				float every;
			} gc;

			struct {
				struct {
					bool enabled;
				} ultralight, discord;
				struct {
					bool enabled;
					std::string model_path = "";
					std::string encodec_path = "";
				} vall_e;
				struct {
					bool enabled = false;
					bool planner = true;
					uf::stl::string launch;
				} volta;
			} ext;

			struct {
				bool print;
				float every;
			} limiter, fps;
		} engine;
	} config;

	bool requestDedicatedRenderThread = false;

	struct {
		int phase = -1;
		uf::Serializer payload;
	} sceneTransition;
}

namespace {
	void printPool( const uf::MemoryPool& pool, const uf::stl::string& name ) {
		if ( pool.size() <= 0 ) return;
		UF_MSG_DEBUG_IN(Memory, "{} pool:", name);
		uf::Serializer json(pool.stats( true ));
		ext::json::forEach( json, [&]( const uf::stl::string& key, ext::json::Value& value ){
			UF_MSG_DEBUG_IN(Memory, "   {}: {}", key, value.as<uf::stl::string>() );
		});
	}
}

namespace {
	size_t refreshRate = 0; // the display's (window.refresh rate, as the window was made)
	// frames a second at most: a number (0: none) or "auto", the display's
	void limitFramerate( const ext::json::Value& framerate, const ext::json::Value& refreshRate ) {
		size_t limit = framerate.as<uf::stl::string>() == "auto" ? refreshRate.as<size_t>( 0 ) : framerate.as<size_t>( 0 );
		::times.limiter = limit != 0 ? 1.0 / limit : 0;
		uf::frameLimiter = ::times.limiter;
		UF_MSG_DEBUG_IN(Engine, "Limiter set to {} ms", ::times.limiter);
	}
	// the settings a menu shows that are the engine's (the window's are the client's, the Gui's its own)
	void declareSettings() {
		using uf::settings::Apply;
		auto json = []( const char* text ) { ext::json::Value value; ext::json::decode( value, uf::stl::string( text ) ); return value; };
		auto among = []( const uf::stl::vector<uf::stl::string>& names ) { ext::json::Value value = ext::json::array(); for ( auto& name : names ) value.emplace_back( name ); return value; };

		uf::settings::declare( { "engine.renderer", "the renderer", Apply::RENDERER, among( uf::renderer::backends() ) }, []( ext::json::Value& json ){
			uf::renderer::restart( json["value"].as<uf::stl::string>() );
		} );
		uf::settings::declare( { "engine.limiters.framerate", "frames a second at most (0: none, \"auto\": the display's)" }, []( ext::json::Value& json ){
			ext::json::Value rate; rate = ::refreshRate;
			::limitFramerate( json["value"], rate );
		} );
		uf::settings::declare( { "engine.audio.mute", "no sound", Apply::LIVE, json( "[true,false]" ) }, []( ext::json::Value& json ){
			uf::audio::muted = json["value"].as<bool>();
		} );
		for ( const char* kind : { "sfx", "bgm", "voice" } ) {
			const uf::stl::string name = uf::stl::string( "engine.audio.volumes." ) + kind;
			uf::settings::declare( { name, FMT_FORMAT( "the {} volume (a scene's own does not change it once set)", kind ), Apply::LIVE, json( "{\"min\":0,\"max\":1}" ) }, [kind = uf::stl::string( kind )]( ext::json::Value& json ){
				float volume = json["value"].as<float>();
			#if UF_AUDIO_MAPPED_VOLUMES
				uf::audio::volumes[kind] = volume;
			#else
				if ( kind == "sfx" ) uf::audio::volumes::sfx = volume;
				else if ( kind == "bgm" ) uf::audio::volumes::bgm = volume;
				else uf::audio::volumes::voice = volume;
			#endif
			} );
		}
		// (window.mouse.sensitivity: the cameras' block, ext::PlayerCameraBehavior)

		// the keys (input.binds.<key>: its command line; not declared one by one), given again when one changes
		auto rebind = []{
			uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> binds;
			ext::json::forEach( uf::settings::get( "input.binds" ), [&]( const uf::stl::string& key, const ext::json::Value& line ){ binds.emplace_back( key, line.as<uf::stl::string>( "" ) ); } );
			uf::inputs::bind( binds );
		};
		rebind();
		uf::hooks.addHook( "settings:Changed", [rebind]( ext::json::Value& json ){ if ( json["name"].as<uf::stl::string>( "" ).starts_with( "input.binds" ) ) rebind(); } );
		// (the quality's, the GI's, the path tracer's and a backend's own are their blocks' properties: uf::scene::Settings, ext::vulkan::Configuration)
	}
}

void UF_API uf::load() {
	uf::pack::mountAddons(); // (before anything is read: an addon's configs are over data/'s)
	uf::settings::load();
}
void UF_API uf::load( ext::json::Value& json ) {
	auto& configWindowJson = json["window"];
	auto& configEngineJson = json["engine"];

	auto& configEngineExtJson = configEngineJson["ext"];
	auto& configEngineSceneJson = configEngineJson["scenes"];
	auto& configEngineGraphJson = configEngineJson["graph"];
	auto& configEngineDebugJson = configEngineJson["debug"];
	auto& configEngineAudioJson = configEngineJson["audio"];
	auto& configEngineLimitersJson = configEngineJson["limiters"];
	auto& configEngineThreadJson = configEngineJson["threads"];
	auto& configEnginePhysicsJson = configEngineJson["physics"];
	auto& configEnginePhysicsSolverJson = configEnginePhysicsJson["solvers"];
	auto& configEnginePhysicsCorrectionJson = configEnginePhysicsJson["correction"];
	auto& configEnginePhysicsBvhJson = configEnginePhysicsJson["bvh"];
	auto& configEnginePhysicsDebugDrawJson = configEnginePhysicsJson["debug draw"];
#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
	auto& configEngineExtFfxJson = configEngineExtJson["fsr"];
#endif
#if UF_USE_VALL_E
	auto& configEngineExtValleJson = configEngineExtJson["vall_e"];
#endif
#if UF_USE_VOLTA
	auto& configEngineExtVoltaJson = configEngineExtJson["volta"];
#endif
#if UF_USE_ULTRALIGHT
	auto& configEngineExtUltralightJson = configEngineExtJson["ultralight"];
#endif
	auto& configRenderJson = configEngineExtJson[ uf::renderer::backend ? uf::renderer::backend->name : "software" ];
	auto& configRenderExperimentalJson = configRenderJson["experimental"];

	// Scene settings
	{
		uf::matrix::reverseInfiniteProjection = configEngineSceneJson["matrix"]["reverseInfinite"].as( uf::matrix::reverseInfiniteProjection );
	}

	// Graph settings
	{
		uf::graph::initialBufferElements = configEngineGraphJson["initial buffer elements"].as(uf::graph::initialBufferElements);
		// a graph's storage is its scene's: the object/graph/global modes are retired (the renderer owns what is on the GPU)
		if ( configEngineGraphJson["storage mode"].is<uf::stl::string>() && uf::string::lowercase( configEngineGraphJson["storage mode"].as<uf::stl::string>() ) != "scene" ) {
			UF_MSG_WARNING( "engine.graph.storage mode {} is retired: a graph's storage is its scene's", configEngineGraphJson["storage mode"].as<uf::stl::string>() );
		}
		uf::graph::storageMode = pod::Graph::Storage::SCENE;
	}

	// Various debug settings
	{
		::config.engine.gc.every = configEngineDebugJson["garbage collection"]["every"].as(::config.engine.gc.every);
		::config.engine.gc.announce = configEngineDebugJson["garbage collection"]["announce"].as(::config.engine.gc.announce);

		::config.engine.limiter.print = configEngineDebugJson["framerate"]["print"].as(::config.engine.limiter.print);
		::config.engine.fps.print = configEngineDebugJson["framerate"]["print"].as(::config.engine.fps.print);
		::config.engine.fps.every = configEngineDebugJson["framerate"]["every"].as(::config.engine.fps.every);
		
		// which UF_MSG_DEBUG_IN categories print: all unless the config says `"log": { "asset": false }`
		for ( size_t i = 0; i < uf::io::categoryCount(); ++i ) {
			uf::stl::string name = uf::io::categoryName( i );
			uf::io::setCategory( name, configEngineDebugJson["log"][name].as( true ) );
		}

		// debug builds should signal a missing asset with a crash, release should just gracefully emit an error
		if ( configEngineDebugJson["loader"]["assert"].as<uf::stl::string>() == "auto" ) {
		#if UF_DEBUG
			uf::Object::assertionLoad = true;
			uf::asset::assertionLoad = true;
		#else
			uf::Object::assertionLoad = false;
			uf::asset::assertionLoad = false;
		#endif
		} else {
			uf::Object::assertionLoad = configEngineDebugJson["loader"]["assert"].as( uf::Object::assertionLoad );
			uf::asset::assertionLoad = configEngineDebugJson["loader"]["assert"].as( uf::asset::assertionLoad );
		}
		if ( configEngineDebugJson["loader"]["async"].as<uf::stl::string>() == "auto" ) {
			// a graph is processed into the scene's storage as it is drawn from: not off the main thread until it is processed apart and merged on it
			uf::asset::asyncQueue = false;
		} else {
			uf::asset::asyncQueue = configEngineDebugJson["loader"]["async"].as( uf::asset::asyncQueue );
		}
		
		uf::userdata::autoDestruct = configEngineDebugJson["userdata"]["auto destruct"].as( uf::userdata::autoDestruct );
		uf::userdata::autoValidate = configEngineDebugJson["userdata"]["auto validate"].as( uf::userdata::autoValidate );
		
		uf::Object::deferLazyCalls = configEngineDebugJson["hooks"]["defer lazy calls"].as( uf::Object::deferLazyCalls );
		uf::scene::printTaskCalls = configEngineDebugJson["scene"]["print task calls"].as( uf::scene::printTaskCalls );
	}
	// Limiter settings
	{
		::refreshRate = configWindowJson["refresh rate"].as<size_t>( 0 );
		::limitFramerate( configEngineLimitersJson["framerate"], configWindowJson["refresh rate"] );
		/* Max delta time */{
			size_t limit = configEngineLimitersJson["deltaTime"].as<size_t>();
			uf::time::clamp = limit != 0 ? 1.0 / limit : 0;
		}
	}

	// Thread settings
	{
		if ( configEngineThreadJson["frame limiter"].as<uf::stl::string>() == "auto" && configWindowJson["refresh rate"].is<size_t>() ) {
			float scale = 2.0;
			size_t refreshRate = configWindowJson["refresh rate"].as<size_t>();
			configEngineThreadJson["frame limiter"] = refreshRate * scale;
			UF_MSG_DEBUG_IN(Engine, "Setting thread frame limiter to {}", (int) refreshRate * scale);
		}

		/* Thread frame limiter */ {
			size_t limit = configEngineThreadJson["frame limiter"].as<size_t>();
			uf::thread::limiter = limit != 0 ? 1.0 / limit : 0;
		}

		// Set worker threads
		if ( configEngineThreadJson["workers"].as<uf::stl::string>() == "auto" ) {
		#if UF_ENV_DREAMCAST
			auto threads = 1;
		#else
			auto threads = std::max( 1, (int) std::thread::hardware_concurrency() - 1 ) / 2;
		#endif
			configEngineThreadJson["workers"] = threads;
			uf::thread::workers = configEngineThreadJson["workers"].as<size_t>();
			UF_MSG_DEBUG_IN(Thread, "Using {} worker threads", threads);
		} else if ( configEngineThreadJson["workers"].is<size_t>() ) {
			auto threads = configEngineThreadJson["workers"].as<size_t>();
			uf::thread::workers = threads;
			UF_MSG_DEBUG_IN(Thread, "Using {} worker threads", threads);
		}
	}

	// Physics settings
	{
		uf::physics::settings.async = configEnginePhysicsJson["async"].as(uf::physics::settings.async);
		uf::physics::settings.interpolate = configEnginePhysicsJson["interpolate"].as(uf::physics::settings.interpolate);
		uf::physics::settings.timestep = configEnginePhysicsJson["timestep"].as(uf::physics::settings.timestep);
		uf::physics::settings.fixedStep = configEnginePhysicsJson["fixed step"].as(uf::physics::settings.fixedStep);
		uf::physics::settings.substeps = configEnginePhysicsJson["substeps"].as(uf::physics::settings.substeps);
		uf::physics::settings.maxSteps = configEnginePhysicsJson["max steps"].as(uf::physics::settings.maxSteps);
		uf::physics::settings.restitutionThreshold = configEnginePhysicsJson["restitution threshold"].as(uf::physics::settings.restitutionThreshold);
		uf::physics::settings.startAsleepInside = configEnginePhysicsJson["start asleep inside"].as(uf::physics::settings.startAsleepInside);

		if ( ext::json::isObject( configEnginePhysicsSolverJson ) ) {
			uf::physics::settings.useGjk = configEnginePhysicsSolverJson["gjk"].as(uf::physics::settings.useGjk);
			uf::physics::settings.blockContactSolver = configEnginePhysicsSolverJson["block"].as(uf::physics::settings.blockContactSolver);
			uf::physics::settings.warmupSolver = configEnginePhysicsSolverJson["warmup"].as(uf::physics::settings.warmupSolver);
			uf::physics::settings.resolveBlockContact = configEnginePhysicsSolverJson["resolve invalid"].as(uf::physics::settings.resolveBlockContact);
			uf::physics::settings.solverIterations = configEnginePhysicsSolverJson["iterations"].as(uf::physics::settings.solverIterations);
		}
		if ( ext::json::isObject( configEnginePhysicsCorrectionJson ) ) {
			uf::physics::settings.ngsPositionSolver = configEnginePhysicsCorrectionJson["ngs"].as(uf::physics::settings.ngsPositionSolver);
			uf::physics::settings.baumgarteCorrectionPercent = configEnginePhysicsCorrectionJson["percent"].as(uf::physics::settings.baumgarteCorrectionPercent);
			uf::physics::settings.baumgarteCorrectionSlop = configEnginePhysicsCorrectionJson["slop"].as(uf::physics::settings.baumgarteCorrectionSlop);
			uf::physics::settings.maxLinearCorrection = configEnginePhysicsCorrectionJson["max"].as(uf::physics::settings.maxLinearCorrection);
			uf::physics::settings.maxAngularCorrection = configEnginePhysicsCorrectionJson["max angular"].as(uf::physics::settings.maxAngularCorrection);
		}
		if ( ext::json::isObject( configEnginePhysicsBvhJson ) ) {
			uf::physics::settings.broadphaseBvhCapacity = configEnginePhysicsBvhJson["bodies"]["capacity"].as(uf::physics::settings.broadphaseBvhCapacity);
			uf::physics::settings.flattenBvhBodies = configEnginePhysicsBvhJson["bodies"]["flatten"].as(uf::physics::settings.flattenBvhBodies);
			uf::physics::settings.useBvhSahBodies = configEnginePhysicsBvhJson["bodies"]["sah"].as(uf::physics::settings.useBvhSahBodies);
			uf::physics::settings.meshBvhCapacity = configEnginePhysicsBvhJson["meshes"]["capacity"].as(uf::physics::settings.meshBvhCapacity);
			uf::physics::settings.flattenBvhMeshes = configEnginePhysicsBvhJson["meshes"]["flatten"].as(uf::physics::settings.flattenBvhMeshes);
			uf::physics::settings.useBvhSahMeshes = configEnginePhysicsBvhJson["meshes"]["sah"].as(uf::physics::settings.useBvhSahMeshes);
		}
		if ( ext::json::isObject( configEnginePhysicsDebugDrawJson ) ) {
			if ( configEnginePhysicsDebugDrawJson["static"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_STATIC;
			if ( configEnginePhysicsDebugDrawJson["dynamic"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_DYNAMIC;
			if ( configEnginePhysicsDebugDrawJson["player"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_PLAYER;
			if ( configEnginePhysicsDebugDrawJson["npc"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_NPC;
			if ( configEnginePhysicsDebugDrawJson["trigger"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_TRIGGER;
			if ( configEnginePhysicsDebugDrawJson["projectile"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_PROJECTILE;
			if ( configEnginePhysicsDebugDrawJson["character"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_CHARACTER;
			if ( configEnginePhysicsDebugDrawJson["all"].as<bool>() ) uf::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_ALL;
			
			uf::physics::settings.debugDraw.contacts = configEnginePhysicsDebugDrawJson["contacts"].as( uf::physics::settings.debugDraw.contacts );
			uf::physics::settings.debugDraw.constraints = configEnginePhysicsDebugDrawJson["constraints"].as( uf::physics::settings.debugDraw.constraints );
			uf::physics::settings.debugDraw.rays = configEnginePhysicsDebugDrawJson["rays"].as( uf::physics::settings.debugDraw.rays );
			uf::physics::settings.debugDraw.depthTest = configEnginePhysicsDebugDrawJson["depthTest"].as( uf::physics::settings.debugDraw.depthTest );

		} else if ( configEnginePhysicsDebugDrawJson.is<bool>() && configEnginePhysicsDebugDrawJson.as<bool>() ) {
			uf::physics::settings.debugDraw.mask = pod::Collider::CATEGORY_ALL;
			uf::physics::settings.debugDraw.contacts = true;
			uf::physics::settings.debugDraw.constraints = true;
			uf::physics::settings.debugDraw.rays = true;
		}
	}

	// Audio settings
	{
		uf::audio::muted = configEngineAudioJson["mute"].as( uf::audio::muted );
		uf::audio::asyncUpdate = configEngineAudioJson["async update"].as( uf::audio::asyncUpdate );
		uf::audio::streamsByDefault = configEngineAudioJson["streams by default"].as( uf::audio::streamsByDefault );
		uf::audio::bufferSize = configEngineAudioJson["buffers"]["size"].as( uf::audio::bufferSize );
		uf::audio::buffers = configEngineAudioJson["buffers"]["count"].as( uf::audio::buffers );
	#if UF_AUDIO_MAPPED_VOLUMES
		ext::json::forEach( configEngineAudioJson["volumes"], []( const uf::stl::string& key, ext::json::Value& value ){
			float volume; volume = value.as(volume);
			uf::audio::volumes[key] = volume;
		});
	#else
		if ( ext::json::isObject( configEngineAudioJson["volumes"] ) ) {
			uf::audio::volumes::bgm = configEngineAudioJson["volumes"]["bgm"].as(uf::audio::volumes::bgm);
			uf::audio::volumes::sfx = configEngineAudioJson["volumes"]["sfx"].as(uf::audio::volumes::sfx);
			uf::audio::volumes::voice = configEngineAudioJson["volumes"]["voice"].as(uf::audio::volumes::voice);
		}
	#endif
	}

	// Various external settings
#if UF_USE_DISCORD
	{
		::config.engine.ext.discord.enabled = configEngineExtJson["discord"]["enabled"].as(::config.engine.ext.discord.enabled);
	}
#endif
#if UF_USE_IMGUI
	{
		uf::editor::enabled = uf::config["engine"]["editor"]["enabled"].as(uf::editor::enabled);
	}
#endif
#if UF_USE_VALL_E
	// VALL-E settings
	{
		::config.engine.ext.vall_e.enabled = configEngineExtValleJson["enabled"].as(::config.engine.ext.vall_e.enabled);
		::config.engine.ext.vall_e.model_path = configEngineExtValleJson["model_path"].as(::config.engine.ext.vall_e.model_path);
		::config.engine.ext.vall_e.encodec_path = configEngineExtValleJson["encodec_path"].as(::config.engine.ext.vall_e.encodec_path);
	}
#endif
#if UF_USE_VOLTA
	// libvolta: `launch` is a volta_server launch config (or a path to one), plus `planner` {system, max_tokens, temperature}
	{
		::config.engine.ext.volta.enabled = configEngineExtVoltaJson["enabled"].as(::config.engine.ext.volta.enabled);
		::config.engine.ext.volta.planner = configEngineExtVoltaJson["planner"].as(::config.engine.ext.volta.planner);
		uf::Serializer launch = configEngineExtVoltaJson["launch"];
		::config.engine.ext.volta.launch = launch.serialize();
	}
#endif

#if UF_USE_ULTRALIGHT
	// Ultralight settings (painfully unused)
	{
		::config.engine.ext.ultralight.enabled = configEngineExtUltralightJson["enabled"].as(::config.engine.ext.ultralight.enabled);
		ext::ultralight::scale = configEngineExtUltralightJson["scale"].as( ext::ultralight::scale );
		ext::ultralight::log = configEngineExtUltralightJson["log"].as( ext::ultralight::log );
	}
#endif

	// Renderer settings (the backend reads its own in uf::initialize)
	{
	#if 1
		uf::renderer::settings::experimental::dedicatedThread = false;
		::requestDedicatedRenderThread = configRenderExperimentalJson["dedicated thread"].as( uf::renderer::settings::experimental::dedicatedThread );
	#else
		uf::renderer::settings::experimental::dedicatedThread = configRenderExperimentalJson["dedicated thread"].as( uf::renderer::settings::experimental::dedicatedThread );
	#endif
	}
#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
	ext::fsr::preset = configEngineExtFfxJson["preset"].as(ext::fsr::preset);
	ext::fsr::jitterScale = configEngineExtFfxJson["jitter scale"].as(ext::fsr::jitterScale);
	ext::fsr::sharpness = configEngineExtFfxJson["sharpness"].as(ext::fsr::sharpness);
	
	ext::fsr::frameUpscale = configEngineExtFfxJson["upscale"].as(ext::fsr::frameUpscale);
	ext::fsr::frameInterpolation = configEngineExtFfxJson["interpolation"].as(ext::fsr::frameInterpolation);
	
	if ( !configEngineExtFfxJson["enabled"].as(true) ) {
		ext::fsr::frameUpscale = false;
		ext::fsr::frameInterpolation = false;
	}
#endif
}

namespace {
	uf::Serializer configuredRenderer; // the block it was configured from
	// the backend's settings from its block of the config (engine.ext.<name>), and the size (at launch: a swap keeps the window's)
	void configureRenderer( bool size ) {
		auto& configRenderJson = uf::config["engine"]["ext"][ uf::renderer::backend->name ];
		uf::renderer::settings::msaa = configRenderJson["framebuffer"]["msaa"].as( uf::renderer::settings::msaa );
		if ( size && ext::json::isArray( configRenderJson["framebuffer"]["size"] ) ) {
			uf::renderer::settings::width = configRenderJson["framebuffer"]["size"][0].as(uf::renderer::settings::width);
			uf::renderer::settings::height = configRenderJson["framebuffer"]["size"][1].as(uf::renderer::settings::height);
		}
		uf::renderer::configure( configRenderJson );
		::configuredRenderer = configRenderJson;
	}
	// a restart (uf::renderer::restart): what holds the renderer's objects forgets them, it goes, the one asked for (or it again) is made, and they are registered with it again
	void restartRenderer( uf::stl::string name ) {
		if ( name.empty() ) name = uf::renderer::backend->name;
		UF_MSG_INFO( "renderer: {} made again as {}", uf::renderer::backend->name, name );
		// what streams in arrives first: its last steps (queued for this thread) write into the meshes and images that are let go and read again below
		{
			auto& main = uf::thread::get( uf::thread::mainThreadName );
			const auto until = std::chrono::steady_clock::now() + std::chrono::seconds( 10 );
			while ( uf::graph::reading() > 0 && std::chrono::steady_clock::now() < until ) { uf::thread::process( main ); std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) ); }
			if ( uf::graph::reading() > 0 ) UF_MSG_WARNING( "renderer: {} reads still not arrived after 10 s", uf::graph::reading() );
			uf::thread::process( main );
		}
		uf::renderer::flush();
		uf::renderer::synchronize();

		uf::hooks.call( "renderer:Lost" );
		uf::graph::lost();
		uf::gui::lost();
		uf::debug::lost();
		uf::text::lost();
		uf::renderer::destroy();

		const auto* was = uf::renderer::backend;
		if ( !uf::renderer::select( name ) ) UF_MSG_ERROR( "renderer `{}` is not built in, `{}` made again", name, uf::renderer::backend->name );
		uf::config["engine"]["renderer"] = uf::renderer::backend->name;
		uf::settings::refresh( "engine.renderer", false );
		// the same one keeps its settings unless its block changed (a setting's restart)
		if ( uf::renderer::backend != was || uf::config["engine"]["ext"][ uf::renderer::backend->name ] != ::configuredRenderer ) ::configureRenderer( false );
		if ( uf::renderer::backend != was && uf::renderer::window && uf::renderer::window->remake() ) UF_MSG_INFO( "renderer: its window made again for {}", uf::renderer::backend->name );
		uf::renderer::initialize();

		uf::graph::gained();
		uf::hooks.call( "renderer:Gained" );
		uf::renderer::states::rebuild = true;
	}
}

void UF_API uf::initialize() {
	/* Setup deferred Main thread */ {
		uf::thread::get(uf::thread::mainThreadName);
	}
	/* Setup non-blocking, asynchronous thread */ {
		uf::thread::get(uf::thread::asyncThreadName);
	}
	/* set JSON implicit preferences */ {
		ext::json::PREFERRED_ENCODING = uf::config["engine"]["ext"]["json"]["encoding"].as(ext::json::PREFERRED_ENCODING);
		ext::json::PREFERRED_COMPRESSION = uf::config["engine"]["ext"]["json"]["compression"].as(ext::json::PREFERRED_COMPRESSION);

		UF_MSG_DEBUG_IN(Engine, "Setting JSON implicit preference: {}.{}", ext::json::PREFERRED_ENCODING, ext::json::PREFERRED_COMPRESSION);
	}

	/* Arguments */ { // (`--name=value` ones are settings: uf::settings::load)
		auto& arguments = uf::config["arguments"];
		for ( auto& arg : uf::arguments ) arguments.emplace_back( arg );
	}
	/* Seed */ {
		std::srand(std::time(NULL));
	}
	/* Open output file */ {
		// (a stream of its own: it is opened on disk, not through the VFS)
		uf::vfs::mkdir( "user://logs" );
		::io.filenames.output = uf::vfs::resolveBase( "user://logs/output.txt" );
		::io.output.open(::io.filenames.output.c_str());
	}
	/* Initialize timers */ {
		::times.sys.start();
	}
	/* Read persistent data */ {
		// #include "./inits/persistence.inl"
	}

	/* Set memory pool sizes */ {
		auto& configMemoryPoolJson = uf::config["engine"]["memory pool"];

		// check if we are even allowed to use memory pools
		bool enabled = configMemoryPoolJson["enabled"].as(true);
		auto deduceSize = [enabled]( const ext::json::Value& value ) -> size_t {
			if ( !enabled ) return 0;
			if ( value.is<size_t>() ) return value.as<size_t>();
			if ( value.is<uf::stl::string>() ) {
				uf::stl::string str = value.as<uf::stl::string>();
				if (str.empty()) return 0;

				char* endPtr = nullptr;
				size_t requested = std::strtoull(str.c_str(), &endPtr, 10);

				if (endPtr == str.c_str()) return 0;

				while (*endPtr == ' ') endPtr++;

				if (*endPtr != '\0') {
					switch (*endPtr) {
						case 'K': case 'k': return requested * 1024;
						case 'M': case 'm': return requested * 1024 * 1024;
						case 'G': case 'g': return requested * 1024 * 1024 * 1024;
					}
				}
				return requested;
			}
			return 0;
		};
		// set memory pool alignment requirements
		uf::memoryPool::alignment = configMemoryPoolJson["alignment"].as( uf::memoryPool::alignment );
		// set memory pool sizes
		size_t size = deduceSize( configMemoryPoolJson["size"] );
		UF_MSG_DEBUG_IN(Memory, "Requesting {} bytes for global memory pool: {}", (size_t) size, (void*) &uf::memoryPool::global);
		uf::memoryPool::global.initialize( size );
		uf::memoryPool::subPool = configMemoryPoolJson["subPools"].as( uf::memoryPool::subPool );
		if ( size <= 0 || uf::memoryPool::subPool ) {
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["component"] );
				uf::component::memoryPool.initialize( size );
				UF_MSG_DEBUG_IN(Memory, "Requested {} bytes for component memory pool: {}", (int) size, uf::component::memoryPool.data().memory);
			}
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["userdata"] );
				uf::userdata::memoryPool.initialize( size );
				UF_MSG_DEBUG_IN(Memory, "Requested {} bytes for userdata memory pool: {}", (int) size, uf::userdata::memoryPool.data().memory);
			}
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["entity"] );
				uf::Entity::memoryPool.initialize( size, pod::MemoryPool::Strategy::POOL, sizeof(uf::Entity) );
				UF_MSG_DEBUG_IN(Memory, "Requested {} bytes for entity memory pool: {}", (int) size, uf::Entity::memoryPool.data().memory);
			}
		}
		uf::allocator::override( configMemoryPoolJson["override"].as<bool>() );
	}

#if UF_USE_LUCID
	/* lucid's link (a Dreamcast started by its stub): a channel for the commands' lines */ {
		ext::lucid::initialize( "engine" );
	}
#endif
	/* Setup commands */ {
		uf::console::initialize();
	}

#if UF_USE_VALVE
	/* Mount games */ {
		auto& games = uf::config["engine"]["ext"]["valve"]["games"];
		ext::json::forEach( games, []( const uf::stl::string& uri ) {
			ext::valve::mountGame( uri );
		});
	}
	/* Load VPKs */ {
		auto& vpks = uf::config["engine"]["ext"]["valve"]["vpks"];
		ext::json::forEach( vpks, []( const uf::stl::string& uri ) {
			ext::valve::mountVpk( uri );
		});
	}
#endif

	/* Create initial scene (kludge) */ {
		uf::Scene& scene = uf::instantiator::instantiate<uf::Scene>();
		uf::scene::scenes.emplace_back(&scene);
	}

	uf::load( uf::config );

	// the renderer: the one asked for at launch, else the config's (engine.renderer), else vulkan if it is built in
	{
		auto& configured = uf::config["engine"]["renderer"];
		const bool asked = !uf::rendererRequested.empty() || configured.is<uf::stl::string>();
		const uf::stl::string name = !uf::rendererRequested.empty() ? uf::rendererRequested : configured.as<uf::stl::string>( "vulkan" );
		if ( !uf::renderer::select( name ) && asked ) UF_MSG_ERROR( "renderer `{}` is not built in, using `{}`", name, uf::renderer::backend->name );
		uf::config["engine"]["renderer"] = uf::renderer::backend->name; // (the one drawing: what `engine.renderer` reads)
	}
	// renderer settings: the size is the engine's, the rest its backend's
	::configureRenderer( true );
	::declareSettings();

	/* Init controllers */ {
		spec::controller::initialize();
	}

#if UF_USE_LUA
	/* Lua */ {
		auto& configLuaJson = uf::config["engine"]["ext"]["lua"];

		ext::lua::main = uf::io::root + "/scripts/main.lua";

		ext::lua::enabled = configLuaJson["enabled"].as(ext::lua::enabled);
		ext::lua::main = configLuaJson["main"].as(ext::lua::main);
		ext::json::forEach( configLuaJson["modules"], []( const uf::stl::string& key, ext::json::Value& value ){
			ext::lua::modules[key] = value.as<uf::stl::string>();
		});
		ext::lua::initialize();
	}
#endif

#if UF_USE_OPENAL || UF_ENV_DREAMCAST
	/* Initialize OpenAL */ if ( !uf::audio::muted ) {
		ext::al::initialize();
	}
#endif

	/* Initialize Vulkan/OpenGL */ {
		uf::renderer::initialize();
		uf::profile::nameThread( uf::thread::mainThreadName );
		uf::gui::initialize();
		uf::inputs::initialize();
		uf::editor::initialize();
	}

	pod::Thread& threadMain = uf::thread::get(uf::thread::mainThreadName);
#if UF_USE_FREETYPE
	{
		ext::freetype::initialize();
	}
#endif
#if UF_USE_DISCORD
	/* Discord */ if ( ::config.engine.ext.discord.enabled ) {
		ext::discord::initialize();
	}
#endif
#if UF_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::initialize();
	}
#endif
#if UF_USE_VOLTA
	// after the renderer, so the arena takes what is left
	if ( ::config.engine.ext.volta.enabled ) {
		ext::volta::initialize( ::config.engine.ext.volta.launch );
		ext::volta::plan( ::config.engine.ext.volta.planner );
	}
	uf::console::registerCommand( "volta", "libvolta: `volta` status, `volta say <text>`, `volta speak <text>`, `volta plan on|off`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		if ( arguments.empty() || arguments[0].empty() ) return ext::volta::status();
		uf::stl::string text;
		for ( size_t i = 1; i < arguments.size(); ++i ) text += ( i > 1 ? " " : "" ) + arguments[i];
		if ( arguments[0] == "plan" ) {
			ext::volta::plan( arguments.size() < 2 || arguments[1] != "off" );
			return ext::volta::status();
		}
		if ( arguments[0] == "say" ) {
			uf::Serializer body = uf::Serializer( uf::stl::string( "{}" ) );
			body["messages"][0]["role"] = "user";
			body["messages"][0]["content"] = text;
			body["max_tokens"] = 200;
			const auto id = ext::volta::chat( body.serialize(), []( const ext::volta::Result& result ) {
				UF_MSG_INFO( "[volta] {} ({} prompt, {} cached, {} out, {:.0f} ms to first, {:.1f} tok/s): {}", result.finish, result.promptTokens, result.cachedTokens, result.completionTokens, result.ttft, result.rate, result.content );
			});
			return id ? FMT_FORMAT( "asked ({})", id ) : "not ready: " + ext::volta::status();
		}
		if ( arguments[0] == "speak" ) {
			ext::json::Value payload;
			payload["text"] = text;
			payload["play"] = true;
			uf::hooks.call( "llm:VALL-E.synthesize", payload );
			return "speaking";
		}
		return "unknown: " + arguments[0];
	});
	// speech, as the vall_e.cpp hook took it: {text, voice, play, callback} plus `speaker` (a voice kept per name) and any of volta's speech fields
	if ( ::config.engine.ext.volta.enabled ) uf::hooks.addHook( "llm:VALL-E.synthesize", [&](ext::json::Value& json){
		uf::Serializer body = json;
		const auto play = body["play"].as<bool>(false);
		const auto callback = body["callback"].as<uf::stl::string>("");
		const auto speaker = body["speaker"].as<uf::stl::string>("");
		body["input"] = body["text"];
		for ( auto key : { "text", "play", "callback", "prom", "speaker" } ) body.erase( key );
		const bool queued = ext::volta::speak( body.serialize(), [play, callback]( bool ok, const pod::PCM& pcm, const uf::stl::string& error ) {
			if ( !ok ) { UF_MSG_ERROR( "[volta] speech failed: {}", error ); return; }
			uf::thread::queue( uf::thread::mainThreadName, [pcm, play, callback]() {
				if ( callback != "" ) { auto copy = pcm; uf::hooks.call( callback, copy ); }
				if ( play ) {
					static pod::AudioClip clip;
					static pod::AudioSource source;
					static bool made = false;
					if ( made ) { uf::audio::stop( source ); source.alSource.set( AL_BUFFER, (ALint) 0 ); }
					if ( uf::audio::load( clip, pcm ) ) {
						if ( !made ) uf::audio::initialize( source );
						made = true;
						uf::audio::bind( source, &clip );
						uf::audio::play( source );
					}
				}
			});
		}, speaker );
		if ( !queued && ext::volta::status().rfind( "failed", 0 ) == 0 ) UF_MSG_WARNING( "[volta] no speech: {}", ext::volta::status() );
	});
#endif
	/* Add hooks */ {
		uf::hooks.addHook( "game:Scene.Load", [&](ext::json::Value& json){
			::sceneTransition.payload = json;
			::sceneTransition.phase = 0;
		});
		uf::hooks.addHook( "system:Quit", [&](ext::json::Value& json){
			if ( json["message"].is<uf::stl::string>() ) {
				UF_MSG_DEBUG_IN(Engine, "{}", json["message"].as<uf::stl::string>() );
			}
			uf::ready = false;
		});
	}

	/* Initialize root scene*/ {
		ext::json::Value payload;
		payload["scene"] = uf::config["engine"]["scenes"]["start"];
		::sceneTransition.payload = payload;
		::sceneTransition.phase = 0;
	}
	
	// engine.debug.tests: the unit tests whose names have it run once at start, their report logged (where no console is at hand: a Dreamcast disc built with DC_TESTS=1)
	{
		auto& debugJson = uf::config["engine"]["debug"];
		if ( debugJson.contains( "tests" ) && debugJson["tests"].is<uf::stl::string>() ) UF_MSG_INFO( "tests: {}", uf::unitTests::execute( debugJson["tests"].as<uf::stl::string>() ) );
	}

	uf::ready = true;
	UF_MSG_INFO("EXT took {} seconds to initialize", ::times.sys.elapsed().asDouble());
}

void UF_API uf::tick() {
	//++uf::time::frame;

	static pod::Thread& threadMain = uf::thread::get(uf::thread::mainThreadName);
#if UF_THREAD_METRICS
	auto activeStart = std::chrono::high_resolution_clock::now();
#endif
	uf::inputs::frame(); // after the window's events (client::tick)
	// the watchdog: a renderer whose device was lost (or hung) is made again; one lost again and again (three times in a minute) is given up on
	if ( uf::renderer::lost() ) {
		static uf::stl::vector<std::chrono::steady_clock::time_point> losses;
		const auto now = std::chrono::steady_clock::now();
		losses.erase( std::remove_if( losses.begin(), losses.end(), [&]( const auto& t ) { return now - t > std::chrono::minutes( 1 ); } ), losses.end() );
		losses.emplace_back( now );
		if ( losses.size() >= 3 ) UF_EXCEPTION( "renderer: {} lost its device {} times in a minute", uf::renderer::backend->name, losses.size() );
		uf::renderer::restart();
	}
	if ( uf::stl::string name; uf::renderer::restartAsked( name ) ) {
		const bool dedicated = uf::renderer::settings::experimental::dedicatedThread;
		uf::renderer::settings::experimental::dedicatedThread = false;
		::restartRenderer( name );
		uf::renderer::settings::experimental::dedicatedThread = dedicated;
	}
#if UF_USE_VOLTA
	ext::volta::ready(); // puts its planner in once the model is loaded
#endif
	{ UF_PROFILE_ZONE("gui tick"); uf::gui::tick(); }

#if 1
	// skip the next tick to load the next scene to ensure nothing's happening
	if ( ::sceneTransition.phase >= 0 ) {
		auto target = ::sceneTransition.payload["scene"].as<uf::stl::string>();
		auto& phase = ::sceneTransition.phase;

		++phase;

	// might be necessary since i bluescreened with a dedicated thread
		uf::renderer::flush();
		uf::renderer::synchronize();

		if ( uf::renderer::settings::experimental::dedicatedThread ) {
			::requestDedicatedRenderThread = true;
			uf::renderer::settings::experimental::dedicatedThread = !uf::renderer::settings::experimental::dedicatedThread;
		}

		uf::scene::unloadScene();
		uf::scene::loadScene( target );

		::sceneTransition.phase = -1;
	
		uf::renderer::flush();
		uf::renderer::synchronize();

		uf::inputs::endFrame();
		return;
	}
#endif

	/* Tick controllers */ {
		spec::controller::tick();
	}
#if UF_USE_OPENVR
	/* OpenVR */ if ( ext::openvr::enabled ) {
		ext::openvr::tick();
	}
#endif
	/* Print Memory Pool Information */  {
		TIMER(1, uf::inputs::kbm::states::P ) {
			UF_MSG_DEBUG_IN(Memory, "==== Memory Pool Information ====");
			::printPool( uf::memoryPool::global, "Global memory" );
			::printPool( uf::Entity::memoryPool, "Entity" );
			::printPool( uf::component::memoryPool, "Component" );
			::printPool( uf::userdata::memoryPool, "Userdata" );
		}
	}
	uf::profile::frame();
	// engine.debug.profile.every: the profiler on from the start, its zones logged and cleared every so many seconds (the Dreamcast has no console to ask with)
	{
		static const double every = uf::settings::get( "engine.debug.profile.every" ).as<double>( 0.0 ); // (once)
		static double last = -1.0;
		static ext::json::Built json; // (what was made before the last of these)
		if ( every > 0.0 ) {
			if ( last < 0.0 ) { uf::profile::command( "start" ); last = uf::time::current; json = ext::json::built(); }
			else if ( uf::time::current - last >= every ) {
				last = uf::time::current;
				UF_MSG_INFO( "profile (the last {} s):\n{}\n{}", every, uf::profile::command( "summary" ), uf::profile::command( "behaviors" ) );
			#if UF_USE_LUA
				if ( ext::lua::enabled ) UF_MSG_INFO( "lua heap: {} KiB", ext::lua::state.memory_used() / 1024 );
			#endif
				if ( uf::renderer::backend ) UF_MSG_INFO( "renderer: {}", uf::renderer::describe() );
				const auto now = ext::json::built();
				UF_MSG_INFO( "json: {} allocations, {} parses", now.allocations - json.allocations, now.parses - json.parses );
				json = now;
				uf::profile::command( "reset" );
			}
		}
	}
	/* A demo that is recording or playing: the player and the bodies it moves are where it says before the step */ {
		UF_PROFILE_ZONE("demo tick");
		uf::demo::tick();
	}
	/* Update physics timer */ {
		// to-do: add setting to either run in main thread or defer to a background thread
		UF_PROFILE_ZONE("physics tick");
		uf::physics::tick();
	}
	/* What the collisions sound like (the last steps': async ones were joined last frame, the next start after the scene tick) */ if ( !uf::scene::scenes.empty() ) {
		UF_PROFILE_ZONE("collision sounds");
		uf::graph::soundCollisions( uf::physics::getWorld() );
	}
	/* Update entities */ {
		UF_PROFILE_ZONE("scene tick");
		uf::scene::tick();
	}
	/* Start the async physics steps (they run while the renderer ticks) */ {
		UF_PROFILE_ZONE("physics dispatch");
		uf::physics::dispatch();
	}
	/* Update graph */ {
	//	uf::graph::tick();
	}

	/* Tick Main Thread Queue */ {
		UF_PROFILE_ZONE("main thread queue");
		uf::thread::process( threadMain );
	}
#if UF_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::tick();
	}
#endif
	/* Update vulkan */ {
		UF_PROFILE_ZONE("renderer tick");
		uf::renderer::tick();
	}
	/* Wait for the async physics steps and present their result */ {
		UF_PROFILE_ZONE("physics join");
		uf::physics::join();
	}

#if UF_USE_DISCORD
	/* Discord */ if ( ::config.engine.ext.discord.enabled ) {
		ext::discord::tick();
	}
#endif
#if UF_USE_LUCID
	/* lucid: what the PC asked of the program (its stop is a quit) */ if ( ext::lucid::linked ) {
		ext::lucid::tick();
	}
#endif
	{ UF_PROFILE_ZONE("editor tick"); uf::editor::tick(); }
	
	// what was taken out is freed (always: without it nothing is, and freeing at once frees what a frame still draws)
	TIMER( ::config.engine.gc.every ) {
		size_t collected = uf::instantiator::collect();
		if ( collected > 0 && ::config.engine.gc.announce ) UF_MSG_DEBUG_IN(Memory, "GC collected {} unused entities", (int) collected);
	}
#if UF_THREAD_METRICS
	// Mark the end of active work and the start of idle/sleep time
	auto idleStart = std::chrono::high_resolution_clock::now();
#endif

#if !UF_ENV_DREAMCAST
	if ( uf::frameLimiter > 0 ) {
		static auto nextFrameTime = std::chrono::steady_clock::now();
		
		double limiterMs = uf::frameLimiter * 1000.0;
		auto limiterDuration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double, std::milli>(limiterMs));
		nextFrameTime += limiterDuration;

		auto now = std::chrono::steady_clock::now();
		if ( now < nextFrameTime ) {
			auto timeRemaining = nextFrameTime - now;
			if ( timeRemaining > std::chrono::milliseconds(2) ) std::this_thread::sleep_for(timeRemaining - std::chrono::milliseconds(1));
			while ( std::chrono::steady_clock::now() < nextFrameTime ) std::this_thread::yield();
		} else {
			nextFrameTime = std::chrono::steady_clock::now();
		}
	}

	auto& controller = uf::scene::getCurrentScene().getPlayer();
	if ( ::requestDedicatedRenderThread && controller.getName() == "Player" ) {
		::requestDedicatedRenderThread = false;
		uf::renderer::settings::experimental::dedicatedThread = true;
		UF_MSG_DEBUG_IN(Render, "Dedicated render requested");
	}
#endif

#if UF_THREAD_METRICS
	auto tickEnd = std::chrono::high_resolution_clock::now();

	std::chrono::duration<float, std::milli> activeTime = idleStart - activeStart;
	std::chrono::duration<float, std::milli> idleTime = tickEnd - idleStart;
	std::chrono::duration<float, std::milli> frameTime = tickEnd - activeStart;

	threadMain.metrics.activeTimeMs.store(activeTime.count(), std::memory_order_relaxed);
	threadMain.metrics.idleTimeMs.store(idleTime.count(), std::memory_order_relaxed);
	threadMain.metrics.totalFrameTimeMs.store(frameTime.count(), std::memory_order_relaxed);
#endif

	/* FPS Print */ if ( ::config.engine.fps.print ) {
		++::times.frames;
		++::times.total.frames;
		TIMER( ::config.engine.fps.every ) {
			UF_MSG_DEBUG_IN(Engine, "System: {:.3f} ms/frame | Time: {:.3f} | Frames: {} | FPS: {:.3f}", (time * 1000.0 / ::times.frames), time, ::times.frames, ::times.frames / time);
		#if UF_ENV_DREAMCAST
			DC_STATS();
		#endif

			::times.frames = 0;
		}
	}
	uf::inputs::endFrame(); // the keys hidden from this frame (something had the keyboard) are as they were
}
void UF_API uf::render() {
	if ( uf::scene::scenes.empty() ) return;

	if ( ::sceneTransition.phase >= 0 ) {
		return;
	}

#if UF_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::render();
	}
#endif
#if UF_USE_OPENVR
	{
		ext::openvr::synchronize();
	}
#endif
	/* Render scene */ {
	//	uf::renderer::tick();
		UF_PROFILE_ZONE("render");
		uf::renderer::render();
	}
}
void UF_API uf::terminate() {
	/* Kill threads */ {
		uf::thread::terminate();
	}
	/* Terminate controllers */ {
		spec::controller::terminate();
	}
#if UF_USE_VALL_E
	if ( ::config.engine.ext.vall_e.enabled ) {
		ext::vall_e::terminate();
	}
#endif
#if UF_USE_VOLTA
	ext::volta::terminate();
#endif
	uf::editor::terminate();
#if UF_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::terminate();
	}
#endif
#if UF_USE_OPENVR
	/* OpenVR */ if ( ext::openvr::enabled ) {
		ext::openvr::terminate();
	}
#endif
	{
		uf::hooks.removeHooks();
	}
#if UF_USE_LUA
	{
		ext::lua::terminate();
	}
#endif
#if UF_USE_FREETYPE
	{
		ext::freetype::terminate();
	}
#endif
	{
		uf::graph::destroy();
	}
	{
		uf::scene::destroy();
	}
	/* Garbage collection: until nothing is left (freeing one takes out what was still under it) */ {
		size_t collected = 0;
		for ( size_t freed; ( freed = uf::instantiator::collect( true ) ) > 0; ) collected += freed;
		if ( collected > 0 && ::config.engine.gc.announce ) UF_MSG_DEBUG_IN(Memory, "GC collected {} unused entities", (int) collected);
	}

	/* Close vulkan */ {
		uf::renderer::flush();
		uf::renderer::synchronize();

		uf::gui::terminate();
		uf::renderer::destroy();
	}

	#if UF_USE_OPENAL || UF_ENV_DREAMCAST
		/* Initialize OpenAL */ if ( !uf::audio::muted ) {
			ext::al::destroy();
		}
	#endif

	/* Destroy memory pools */ {
		/* The null entity is a static: if its components outlive this point, ~Component runs them at exit —
		 * after the userdata/component pools are gone and possibly after the userdata trait registry has
		 * statically destructed (call through a null trait::destructor). Deterministically empty it here. */
		uf::Entity::null.destroyComponents();
		uf::component::memoryPool.destroy();
		uf::userdata::memoryPool.destroy();
		uf::Entity::memoryPool.destroy();

		// do NOT destroy uf::memoryPool::global here. Engine-wide statics (the iostream history, console maps, ...)
		// keep allocating through uf::Allocator after this point — and destroy() only zeroes size/memory, leaving
		// the buddy free-lists/bitset pointing into the freed arena. The very next UF_MSG_* would allocate from
		// that corpse (segfault or an endless free-list walk). Let it be statically destructed instead.
	}

	/* Print system stats */ {
		::times.total.time = ::times.sys.elapsed().asDouble();
		UF_MSG_DEBUG_IN(Engine, "System: Total Time: {} | Total Frames: {} | Average FPS: {}", ::times.total.time, ::times.total.frames, ::times.total.frames / ::times.total.time);
	}

	/* Flush input buffer */ {
		::io.output << ::io.input << "\n";
		for ( const auto& str : uf::iostream.getHistory() ) ::io.output << str << "\n";
		::io.output << "\nTerminated after " << ::times.sys.elapsed().asDouble() << " seconds" << "\n";
		::io.output.close();
	}
}