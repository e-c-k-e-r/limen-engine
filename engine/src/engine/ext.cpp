#include <limen/engine/ext.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/window/window.h> // DC_STATS: the Dreamcast's memory counts
#include <limen/utils/debug/profile.h>
#include <optional>

#include <fstream>
#include <regex>
#include <cstdlib>

#include <sys/stat.h>

#include <limen/utils/time/time.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/string/string.h>
#include <limen/utils/string/ext.h>
#include <limen/ext/json/json.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/image/image.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/graphic/graphic.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/http/http.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/inputs.h>
#include <limen/spec/terminal/terminal.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/memory/string.h>

#include <limen/engine/entity/entity.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/demo/demo.h>
#include <limen/engine/save/save.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/asset/pack.h>
#include <limen/utils/io/vfs.h>

#include <limen/utils/math/physics.h>

#include <limen/ext/ext.h>
#include <limen/ext/openal/openal.h>
#include <limen/ext/freetype/freetype.h>
#include <limen/ext/discord/discord.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/ext/lucid/lucid.h>
#include <limen/ext/lua/lua.h>
#include <limen/ext/ultralight/ultralight.h>
#include <limen/ext/ffx/fsr.h>
#include <limen/engine/editor/editor.h>
#include <limen/ext/vall_e/vall_e.h>
#include <limen/ext/volta/volta.h>
#include "audio/emitter/behavior.h"
#include <limen/engine/gui/gui.h>
#include <limen/utils/debug/draw.h>
#include <limen/utils/text/world.h>
#include <limen/engine/effect/effect.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/items.h>
#if LIMEN_USE_LGS
#include <limen/ext/lgs/mis.h>
#endif


bool limen::ready = false;
bool limen::headless = false; // set at launch from --headless (to-do: bind to config as well)
float limen::frameLimiter = 1.0f / 144.0f;
bool limen::paused = false;
uint32_t limen::stepBudget = 0;
bool limen::socketRequested = false;
limen::stl::string limen::socketPath = "";
limen::stl::string limen::rendererRequested = "";
limen::stl::vector<limen::stl::string> limen::arguments;
ext::json::Value limen::config;

namespace {
	struct {
		limen::stl::string input;
		FILE* output = NULL; // (stdio, not an ofstream: iostreams' locales cost the Dreamcast a quarter of a megabyte)

		struct {
			limen::stl::string output;
		} filenames;
	} io;

	struct {
		pod::Timer<> sys = pod::Timer<>(false);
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
					limen::stl::string launch;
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
		limen::stl::string scene, map;
	} sceneTransition;
	// engine.debug.tests' filter, run once the start scene is loaded ("" runs every test)
	std::optional<limen::stl::string> startupTests;

	// speech's one clip and source, closed before the OpenAL context (terminate) rather than at static exit
	struct SpeechAudio {
		limen::audio::Clip clip;
		limen::audio::Source source;
		bool initialized = false;
	};
	SpeechAudio* speechAudio = NULL;
	void destroySpeech() {
		delete speechAudio;
		speechAudio = NULL;
	}
}

namespace {
	void printPool( const limen::MemoryPool& pool, const limen::stl::string& name ) {
		if ( limen::memory_pool::size( pool ) <= 0 ) return;
		LIMEN_MSG_DEBUG_IN(Memory, "{} pool:", name);
		const auto json = ext::json::decode( limen::memory_pool::stats( pool, true ) );
		for ( const auto& [ key, value ] : json.items() ) LIMEN_MSG_DEBUG_IN(Memory, "   {}: {}", key, value.as<limen::stl::string>() );
	}
}

namespace {
	size_t refreshRate = 0; // the display's window.refresh rate at window creation
	// fps cap: a number, 0: none, or "auto": the display's
	void limitFramerate( const ext::json::Value& framerate, const ext::json::Value& refreshRate ) {
		size_t limit = framerate.as<limen::stl::string>() == "auto" ? refreshRate.as<size_t>( 0 ) : framerate.as<size_t>( 0 );
		::times.limiter = limit != 0 ? 1.0 / limit : 0;
		limen::frameLimiter = ::times.limiter;
		LIMEN_MSG_DEBUG_IN(Engine, "Limiter set to {} ms", ::times.limiter);
	}
	// the engine's menu settings; the window's are the client's, the Gui's its own
	void declareSettings() {
		using limen::settings::Apply;
		auto json = []( const char* text ) { ext::json::Value value; ext::json::decode( value, limen::stl::string( text ) ); return value; };
		auto among = []( const limen::stl::vector<limen::stl::string>& names ) { ext::json::Value value = ext::json::array(); for ( auto& name : names ) value.emplace_back( name ); return value; };

		limen::settings::declare( { "engine.renderer", "the renderer", Apply::RENDERER, among( limen::renderer::backends() ) }, []( limen::settings::Changed& changed ){
			limen::renderer::restart( limen::settings::get( changed.name ).as<limen::stl::string>() );
		} );
		limen::settings::declare( { "engine.limiters.framerate", "frames a second at most (0: none, \"auto\": the display's)" }, []( limen::settings::Changed& changed ){
			ext::json::Value rate; rate = ::refreshRate;
			::limitFramerate( limen::settings::get( changed.name ), rate );
		} );
		limen::settings::declare( { "engine.audio.mute", "no sound", Apply::LIVE, json( "[true,false]" ) }, []( limen::settings::Changed& changed ){
			limen::audio::muted = limen::settings::get( changed.name ).as<bool>();
		} );
		for ( const char* kind : { "sfx", "bgm", "voice" } ) {
			const limen::stl::string name = limen::stl::string( "engine.audio.volumes." ) + kind;
			limen::settings::declare( { name, FMT_FORMAT( "the {} volume (a scene's own does not change it once set)", kind ), Apply::LIVE, json( "{\"min\":0,\"max\":1}" ) }, [kind = limen::stl::string( kind )]( limen::settings::Changed& changed ){
				float volume = limen::settings::get( changed.name ).as<float>();
			#if LIMEN_AUDIO_MAPPED_VOLUMES
				limen::audio::volumes[kind] = volume;
			#else
				if ( kind == "sfx" ) limen::audio::volumes::sfx = volume;
				else if ( kind == "bgm" ) limen::audio::volumes::bgm = volume;
				else limen::audio::volumes::voice = volume;
			#endif
			} );
		}
		// window.mouse.sensitivity is limen::PlayerCameraBehavior's block

		// input.binds.<key>: a command line each, not declared one by one (a hand's buttons an object: input.binds.right_hand.a); input.sets.<set>: a binding set, a pad's
		// (its binds input.sets.<set>.pad.<button>, its sticks' roles, their dead middle); rebound on any change
		auto rebind = []{
			const auto lines = []( const ext::json::Value& json, const limen::stl::string& prefix, limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>>& into ) {
				for ( const auto& [ key, line ] : json.items() ) {
					if ( ext::json::isObject( line ) ) for ( const auto& [ button, l ] : line.items() ) into.emplace_back( prefix + key + "." + button, l.as<limen::stl::string>( "" ) );
					else into.emplace_back( prefix + key, line.as<limen::stl::string>( "" ) );
				}
			};
			limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> binds;
			lines( limen::settings::get( "input.binds" ), "", binds );
			limen::stl::vector<pod::BindingSet> sets;
			const auto setsJson = limen::settings::get( "input.sets" );
			for ( const auto& [ name, json ] : setsJson.items() ) {
				if ( !ext::json::isObject( json ) ) continue;
				auto& set = sets.emplace_back();
				set.name = name;
				if ( json.contains( "pad" ) ) lines( json["pad"], "pad.", set.binds );
				if ( json.contains( "sticks" ) ) for ( const auto& [ role, stick ] : json["sticks"].items() ) set.sticks.emplace_back( role, stick.as<limen::stl::string>( "" ) );
				if ( json.contains( "deadzone" ) ) set.deadzone = json["deadzone"].as<float>( 0.0f );
			}
			limen::inputs::bind( binds, sets, limen::settings::get( "input.pad.set" ).as<limen::stl::string>( "" ) );
		};
		rebind();
		limen::hook::add( "settings:Changed", [rebind]( limen::settings::Changed& changed ){ if ( changed.name.starts_with( "input.binds" ) || changed.name.starts_with( "input.sets" ) || changed.name == "input.pad.set" ) rebind(); } );
		{
			// the binding set every pad binds by ("": each its own, chosen as it connects by what it has)
			limen::stl::vector<limen::stl::string> names = { "" };
			const auto sets = limen::settings::get( "input.sets" );
			for ( const auto& [ name, set ] : sets.items() ) names.emplace_back( name );
			limen::settings::declare( { "input.pad.set", "the binding set every pad binds by (input.sets), none: each pad's own, as it has a second stick or not", Apply::LIVE, among( names ) } );
		}
		// quality, GI, path tracer and backend settings are their blocks' properties: limen::scene::Settings, ext::vulkan::Configuration
	}
}

void LIMEN_API limen::load() {
	limen::pack::mountAddons(); // before any read: addon configs override data/'s
	limen::settings::load();
}
void LIMEN_API limen::load( ext::json::Value& json ) {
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
#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	auto& configEngineExtFfxJson = configEngineExtJson["fsr"];
#endif
#if LIMEN_USE_VALL_E
	auto& configEngineExtValleJson = configEngineExtJson["vall_e"];
#endif
#if LIMEN_USE_VOLTA
	auto& configEngineExtVoltaJson = configEngineExtJson["volta"];
#endif
#if LIMEN_USE_ULTRALIGHT
	auto& configEngineExtUltralightJson = configEngineExtJson["ultralight"];
#endif
	auto& configRenderJson = configEngineExtJson[ limen::renderer::backend ? limen::renderer::backend->name : "software" ];
	auto& configRenderExperimentalJson = configRenderJson["experimental"];

	// Scene settings
	{
		limen::matrix::reverseInfiniteProjection = configEngineSceneJson["matrix"]["reverseInfinite"].as( limen::matrix::reverseInfiniteProjection );
	}

	// Graph settings
	{
		limen::renderer::initialBufferElements = configEngineGraphJson["initial buffer elements"].as(limen::renderer::initialBufferElements);
	}

	// Various debug settings
	{
		::config.engine.gc.every = configEngineDebugJson["garbage collection"]["every"].as(::config.engine.gc.every);
		::config.engine.gc.announce = configEngineDebugJson["garbage collection"]["announce"].as(::config.engine.gc.announce);

		::config.engine.limiter.print = configEngineDebugJson["framerate"]["print"].as(::config.engine.limiter.print);
		::config.engine.fps.print = configEngineDebugJson["framerate"]["print"].as(::config.engine.fps.print);
		::config.engine.fps.every = configEngineDebugJson["framerate"]["every"].as(::config.engine.fps.every);
		
		// LIMEN_MSG_DEBUG_IN categories that print: all, unless off as in `"log": { "asset": false }`
		for ( size_t i = 0; i < limen::io::categoryCount(); ++i ) {
			limen::stl::string name = limen::io::categoryName( i );
			limen::io::setCategory( name, configEngineDebugJson["log"][name].as( true ) );
		}

		// debug builds should signal a missing asset with a crash, release should just gracefully emit an error
		if ( configEngineDebugJson["loader"]["assert"].as<limen::stl::string>() == "auto" ) {
		#if LIMEN_DEBUG
			limen::Object::assertionLoad = true;
			limen::asset::assertionLoad = true;
		#else
			limen::Object::assertionLoad = false;
			limen::asset::assertionLoad = false;
		#endif
		} else {
			limen::Object::assertionLoad = configEngineDebugJson["loader"]["assert"].as( limen::Object::assertionLoad );
			limen::asset::assertionLoad = configEngineDebugJson["loader"]["assert"].as( limen::asset::assertionLoad );
		}
		if ( configEngineDebugJson["loader"]["async"].as<limen::stl::string>() == "auto" ) {
			// main thread by default; a graph is read and staged apart either way and enters the scene on the main thread
			limen::asset::asyncQueue = false;
		} else {
			limen::asset::asyncQueue = configEngineDebugJson["loader"]["async"].as( limen::asset::asyncQueue );
		}
		
		limen::userdata::autoValidate = configEngineDebugJson["userdata"]["auto validate"].as( limen::userdata::autoValidate );
		
		limen::Object::deferLazyCalls = configEngineDebugJson["hooks"]["defer lazy calls"].as( limen::Object::deferLazyCalls );
		limen::scene::printTaskCalls = configEngineDebugJson["scene"]["print task calls"].as( limen::scene::printTaskCalls );
	}
	// Limiter settings
	{
		::refreshRate = configWindowJson["refresh rate"].as<size_t>( 0 );
		::limitFramerate( configEngineLimitersJson["framerate"], configWindowJson["refresh rate"] );
		/* Max delta time */{
			size_t limit = configEngineLimitersJson["deltaTime"].as<size_t>();
			limen::time::clamp = limit != 0 ? 1.0 / limit : 0;
		}
	}

	// Thread settings
	{
		if ( configEngineThreadJson["frame limiter"].as<limen::stl::string>() == "auto" && configWindowJson["refresh rate"].is<size_t>() ) {
			float scale = 2.0;
			size_t refreshRate = configWindowJson["refresh rate"].as<size_t>();
			configEngineThreadJson["frame limiter"] = refreshRate * scale;
			LIMEN_MSG_DEBUG_IN(Engine, "Setting thread frame limiter to {}", (int) refreshRate * scale);
		}

		/* Thread frame limiter */ {
			size_t limit = configEngineThreadJson["frame limiter"].as<size_t>();
			limen::thread::limiter = limit != 0 ? 1.0 / limit : 0;
		}

		// Set worker threads
		if ( configEngineThreadJson["workers"].as<limen::stl::string>() == "auto" ) {
		#if LIMEN_ENV_DREAMCAST
			auto threads = 1;
		#else
			auto threads = std::max( 1, (int) std::thread::hardware_concurrency() - 1 ) / 2;
		#endif
			configEngineThreadJson["workers"] = threads;
			limen::thread::workers = configEngineThreadJson["workers"].as<size_t>();
			LIMEN_MSG_DEBUG_IN(Thread, "Using {} worker threads", threads);
		} else if ( configEngineThreadJson["workers"].is<size_t>() ) {
			auto threads = configEngineThreadJson["workers"].as<size_t>();
			limen::thread::workers = threads;
			LIMEN_MSG_DEBUG_IN(Thread, "Using {} worker threads", threads);
		}
	}

	// Physics settings
	{
		limen::physics::settings.async = configEnginePhysicsJson["async"].as(limen::physics::settings.async);
		limen::physics::settings.interpolate = configEnginePhysicsJson["interpolate"].as(limen::physics::settings.interpolate);
		limen::physics::settings.timestep = configEnginePhysicsJson["timestep"].as(limen::physics::settings.timestep);
		limen::physics::settings.fixedStep = configEnginePhysicsJson["fixed step"].as(limen::physics::settings.fixedStep);
		limen::physics::settings.substeps = configEnginePhysicsJson["substeps"].as(limen::physics::settings.substeps);
		limen::physics::settings.maxSteps = configEnginePhysicsJson["max steps"].as(limen::physics::settings.maxSteps);
		limen::physics::settings.restitutionThreshold = configEnginePhysicsJson["restitution threshold"].as(limen::physics::settings.restitutionThreshold);
		limen::physics::settings.startAsleepInside = configEnginePhysicsJson["start asleep inside"].as(limen::physics::settings.startAsleepInside);

		if ( ext::json::isObject( configEnginePhysicsSolverJson ) ) {
			limen::physics::settings.useGjk = configEnginePhysicsSolverJson["gjk"].as(limen::physics::settings.useGjk);
			limen::physics::settings.blockContactSolver = configEnginePhysicsSolverJson["block"].as(limen::physics::settings.blockContactSolver);
			limen::physics::settings.warmupSolver = configEnginePhysicsSolverJson["warmup"].as(limen::physics::settings.warmupSolver);
			limen::physics::settings.resolveBlockContact = configEnginePhysicsSolverJson["resolve invalid"].as(limen::physics::settings.resolveBlockContact);
			limen::physics::settings.solverIterations = configEnginePhysicsSolverJson["iterations"].as(limen::physics::settings.solverIterations);
		}
		if ( ext::json::isObject( configEnginePhysicsCorrectionJson ) ) {
			limen::physics::settings.ngsPositionSolver = configEnginePhysicsCorrectionJson["ngs"].as(limen::physics::settings.ngsPositionSolver);
			limen::physics::settings.baumgarteCorrectionPercent = configEnginePhysicsCorrectionJson["percent"].as(limen::physics::settings.baumgarteCorrectionPercent);
			limen::physics::settings.baumgarteCorrectionSlop = configEnginePhysicsCorrectionJson["slop"].as(limen::physics::settings.baumgarteCorrectionSlop);
			limen::physics::settings.maxLinearCorrection = configEnginePhysicsCorrectionJson["max"].as(limen::physics::settings.maxLinearCorrection);
			limen::physics::settings.maxAngularCorrection = configEnginePhysicsCorrectionJson["max angular"].as(limen::physics::settings.maxAngularCorrection);
		}
		if ( ext::json::isObject( configEnginePhysicsBvhJson ) ) {
			limen::physics::settings.broadphaseBvhCapacity = configEnginePhysicsBvhJson["bodies"]["capacity"].as(limen::physics::settings.broadphaseBvhCapacity);
			limen::physics::settings.flattenBvhBodies = configEnginePhysicsBvhJson["bodies"]["flatten"].as(limen::physics::settings.flattenBvhBodies);
			limen::physics::settings.useBvhSahBodies = configEnginePhysicsBvhJson["bodies"]["sah"].as(limen::physics::settings.useBvhSahBodies);
			limen::physics::settings.meshBvhCapacity = configEnginePhysicsBvhJson["meshes"]["capacity"].as(limen::physics::settings.meshBvhCapacity);
			limen::physics::settings.flattenBvhMeshes = configEnginePhysicsBvhJson["meshes"]["flatten"].as(limen::physics::settings.flattenBvhMeshes);
			limen::physics::settings.useBvhSahMeshes = configEnginePhysicsBvhJson["meshes"]["sah"].as(limen::physics::settings.useBvhSahMeshes);
		}
		if ( ext::json::isObject( configEnginePhysicsDebugDrawJson ) ) {
			if ( configEnginePhysicsDebugDrawJson["static"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_STATIC;
			if ( configEnginePhysicsDebugDrawJson["dynamic"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_DYNAMIC;
			if ( configEnginePhysicsDebugDrawJson["player"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_PLAYER;
			if ( configEnginePhysicsDebugDrawJson["npc"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_NPC;
			if ( configEnginePhysicsDebugDrawJson["trigger"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_TRIGGER;
			if ( configEnginePhysicsDebugDrawJson["projectile"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_PROJECTILE;
			if ( configEnginePhysicsDebugDrawJson["character"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_CHARACTER;
			if ( configEnginePhysicsDebugDrawJson["all"].as<bool>() ) limen::physics::settings.debugDraw.mask |= pod::Collider::CATEGORY_ALL;
			
			limen::physics::settings.debugDraw.contacts = configEnginePhysicsDebugDrawJson["contacts"].as( limen::physics::settings.debugDraw.contacts );
			limen::physics::settings.debugDraw.constraints = configEnginePhysicsDebugDrawJson["constraints"].as( limen::physics::settings.debugDraw.constraints );
			limen::physics::settings.debugDraw.rays = configEnginePhysicsDebugDrawJson["rays"].as( limen::physics::settings.debugDraw.rays );
			limen::physics::settings.debugDraw.depthTest = configEnginePhysicsDebugDrawJson["depthTest"].as( limen::physics::settings.debugDraw.depthTest );

		} else if ( configEnginePhysicsDebugDrawJson.is<bool>() && configEnginePhysicsDebugDrawJson.as<bool>() ) {
			limen::physics::settings.debugDraw.mask = pod::Collider::CATEGORY_ALL;
			limen::physics::settings.debugDraw.contacts = true;
			limen::physics::settings.debugDraw.constraints = true;
			limen::physics::settings.debugDraw.rays = true;
		}
	}

	// Audio settings
	{
		limen::audio::muted = configEngineAudioJson["mute"].as( limen::audio::muted );
		limen::audio::asyncUpdate = configEngineAudioJson["async update"].as( limen::audio::asyncUpdate );
		limen::audio::streamsByDefault = configEngineAudioJson["streams by default"].as( limen::audio::streamsByDefault );
		limen::audio::bufferSize = configEngineAudioJson["buffers"]["size"].as( limen::audio::bufferSize );
		limen::audio::buffers = configEngineAudioJson["buffers"]["count"].as( limen::audio::buffers );
	#if LIMEN_AUDIO_MAPPED_VOLUMES
		for ( const auto& [ key, value ] : configEngineAudioJson["volumes"].items() ) {
			float volume; volume = value.as(volume);
			limen::audio::volumes[key] = volume;
		}
	#else
		if ( ext::json::isObject( configEngineAudioJson["volumes"] ) ) {
			limen::audio::volumes::bgm = configEngineAudioJson["volumes"]["bgm"].as(limen::audio::volumes::bgm);
			limen::audio::volumes::sfx = configEngineAudioJson["volumes"]["sfx"].as(limen::audio::volumes::sfx);
			limen::audio::volumes::voice = configEngineAudioJson["volumes"]["voice"].as(limen::audio::volumes::voice);
		}
	#endif
	}

	// Various external settings
#if LIMEN_USE_DISCORD
	{
		::config.engine.ext.discord.enabled = configEngineExtJson["discord"]["enabled"].as(::config.engine.ext.discord.enabled);
	}
#endif
#if LIMEN_USE_VALL_E
	// VALL-E settings
	{
		::config.engine.ext.vall_e.enabled = configEngineExtValleJson["enabled"].as(::config.engine.ext.vall_e.enabled);
		::config.engine.ext.vall_e.model_path = configEngineExtValleJson["model_path"].as(::config.engine.ext.vall_e.model_path);
		::config.engine.ext.vall_e.encodec_path = configEngineExtValleJson["encodec_path"].as(::config.engine.ext.vall_e.encodec_path);
	}
#endif
#if LIMEN_USE_VOLTA
	// libvolta: `launch` is a volta_server launch config or a path to one, plus `planner` {system, max_tokens, temperature}
	{
		::config.engine.ext.volta.enabled = configEngineExtVoltaJson["enabled"].as(::config.engine.ext.volta.enabled);
		::config.engine.ext.volta.planner = configEngineExtVoltaJson["planner"].as(::config.engine.ext.volta.planner);
		ext::json::Value launch = configEngineExtVoltaJson["launch"];
		::config.engine.ext.volta.launch = ext::json::encode( launch );
	}
#endif

#if LIMEN_USE_ULTRALIGHT
	// Ultralight settings (painfully unused)
	{
		::config.engine.ext.ultralight.enabled = configEngineExtUltralightJson["enabled"].as(::config.engine.ext.ultralight.enabled);
		ext::ultralight::scale = configEngineExtUltralightJson["scale"].as( ext::ultralight::scale );
		ext::ultralight::log = configEngineExtUltralightJson["log"].as( ext::ultralight::log );
	}
#endif

	// Renderer settings (the backend reads its own in limen::initialize)
	{
	#if 1
		limen::renderer::settings::experimental::dedicatedThread = false;
		::requestDedicatedRenderThread = configRenderExperimentalJson["dedicated thread"].as( limen::renderer::settings::experimental::dedicatedThread );
	#else
		limen::renderer::settings::experimental::dedicatedThread = configRenderExperimentalJson["dedicated thread"].as( limen::renderer::settings::experimental::dedicatedThread );
	#endif
	}
#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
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
	ext::json::Value configuredRenderer; // the config block last applied
	// the backend's settings from engine.ext.<name>, and the size at launch; a swap keeps the window's
	void configureRenderer( bool size ) {
		auto& configRenderJson = limen::config["engine"]["ext"][ limen::renderer::backend->name ];
		limen::renderer::settings::msaa = configRenderJson["framebuffer"]["msaa"].as( limen::renderer::settings::msaa );
		if ( size && ext::json::isArray( configRenderJson["framebuffer"]["size"] ) ) {
			limen::renderer::settings::width = configRenderJson["framebuffer"]["size"][0].as(limen::renderer::settings::width);
			limen::renderer::settings::height = configRenderJson["framebuffer"]["size"][1].as(limen::renderer::settings::height);
		}
		limen::renderer::configure( configRenderJson );
		::configuredRenderer = configRenderJson;
	}
	// limen::renderer::restart: holders drop their renderer objects, the backend is destroyed, the requested one created, and the objects registered again
	void restartRenderer( limen::stl::string name ) {
		if ( name.empty() ) name = limen::renderer::backend->name;
		LIMEN_MSG_INFO( "renderer: {} made again as {}", limen::renderer::backend->name, name );
		// drain streaming first: its main-thread steps write into the meshes and images released and reread below
		{
			auto& main = limen::thread::get( limen::thread::mainThreadName );
			const auto until = std::chrono::steady_clock::now() + std::chrono::seconds( 10 );
			while ( limen::graph::reading() > 0 && std::chrono::steady_clock::now() < until ) { limen::thread::process( main ); std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) ); }
			if ( limen::graph::reading() > 0 ) LIMEN_MSG_WARNING( "renderer: {} reads still not arrived after 10 s", limen::graph::reading() );
			limen::thread::process( main );
		}
		limen::renderer::flush();
		limen::renderer::synchronize();

		limen::hook::call( "renderer:Lost" );
		limen::graph::lost();
		limen::gui::lost();
		limen::debug::lost();
		limen::text::lost();
		limen::effect::lost();
		limen::renderer::destroy();

		const auto* was = limen::renderer::backend;
		if ( !limen::renderer::select( name ) ) LIMEN_MSG_ERROR( "renderer `{}` is not built in, `{}` made again", name, limen::renderer::backend->name );
		limen::config["engine"]["renderer"] = limen::renderer::backend->name;
		limen::settings::refresh( "engine.renderer", false );
		// the same backend keeps its settings unless its block changed
		if ( limen::renderer::backend != was || limen::config["engine"]["ext"][ limen::renderer::backend->name ] != ::configuredRenderer ) ::configureRenderer( false );
		if ( limen::renderer::backend != was && limen::renderer::window && limen::renderer::window->remake() ) LIMEN_MSG_INFO( "renderer: its window made again for {}", limen::renderer::backend->name );
		limen::renderer::initialize();

		limen::graph::gained();
		limen::hook::call( "renderer:Gained" );
		limen::renderer::states::rebuild = true;
	}
}

void LIMEN_API limen::initialize() {
	/* Setup deferred Main thread */ {
		limen::thread::get(limen::thread::mainThreadName);
	}
	/* Setup non-blocking, asynchronous thread */ {
		limen::thread::get(limen::thread::asyncThreadName);
	}
	/* set JSON implicit preferences */ {
		ext::json::PREFERRED_ENCODING = limen::config["engine"]["ext"]["json"]["encoding"].as(ext::json::PREFERRED_ENCODING);
		ext::json::PREFERRED_COMPRESSION = limen::config["engine"]["ext"]["json"]["compression"].as(ext::json::PREFERRED_COMPRESSION);

		LIMEN_MSG_DEBUG_IN(Engine, "Setting JSON implicit preference: {}.{}", ext::json::PREFERRED_ENCODING, ext::json::PREFERRED_COMPRESSION);
	}

	/* Arguments */ { // `--name=value` ones are settings: limen::settings::load
		auto& arguments = limen::config["arguments"];
		for ( auto& arg : limen::arguments ) arguments.emplace_back( arg );
	}
	/* Seed */ {
		std::srand(std::time(NULL));
	}
	/* Open output file */ {
		// opened on disk, not through the VFS
		limen::vfs::mkdir( "user://logs" );
		::io.filenames.output = limen::vfs::resolveBase( "user://logs/output.txt" );
		::io.output = fopen( ::io.filenames.output.c_str(), "w" );
	}
	/* Initialize timers */ {
		::times.sys.start();
	}
	/* Read persistent data */ {
		// #include "./inits/persistence.inl"
	}

	/* Set memory pool sizes */ {
		auto& configMemoryPoolJson = limen::config["engine"]["memory pool"];

		// check if we are even allowed to use memory pools
		bool enabled = configMemoryPoolJson["enabled"].as(true);
		auto deduceSize = [enabled]( const ext::json::Value& value ) -> size_t {
			if ( !enabled ) return 0;
			if ( value.is<size_t>() ) return value.as<size_t>();
			if ( value.is<limen::stl::string>() ) {
				limen::stl::string str = value.as<limen::stl::string>();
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
		limen::memory_pool::alignment = configMemoryPoolJson["alignment"].as( limen::memory_pool::alignment );
		// set memory pool sizes
		size_t size = deduceSize( configMemoryPoolJson["size"] );
		LIMEN_MSG_DEBUG_IN(Memory, "Requesting {} bytes for global memory pool: {}", (size_t) size, (void*) &limen::memory_pool::global);
		limen::memory_pool::initialize( limen::memory_pool::global, size );
		limen::memory_pool::subPool = configMemoryPoolJson["subPools"].as( limen::memory_pool::subPool );
		if ( size <= 0 || limen::memory_pool::subPool ) {
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["component"] );
				limen::memory_pool::initialize( limen::component::memoryPool, size );
				LIMEN_MSG_DEBUG_IN(Memory, "Requested {} bytes for component memory pool: {}", (int) size, limen::component::memoryPool.memory);
			}
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["userdata"] );
				limen::memory_pool::initialize( limen::userdata::memoryPool, size );
				LIMEN_MSG_DEBUG_IN(Memory, "Requested {} bytes for userdata memory pool: {}", (int) size, limen::userdata::memoryPool.memory);
			}
			{
				size_t size = deduceSize( configMemoryPoolJson["pools"]["entity"] );
				limen::memory_pool::initialize( limen::Entity::memoryPool, size, limen::MemoryPool::Strategy::POOL, sizeof(limen::Entity) );
				LIMEN_MSG_DEBUG_IN(Memory, "Requested {} bytes for entity memory pool: {}", (int) size, limen::Entity::memoryPool.memory);
			}
		}
		limen::allocator::override( configMemoryPoolJson["override"].as<bool>() );
	}

#if LIMEN_USE_LUCID
	/* lucid's link (a Dreamcast started by its stub): a channel for the commands' lines */ {
		ext::lucid::initialize( "engine" );
	}
#endif
	/* Setup commands */ {
		limen::console::initialize();
	}

#if LIMEN_USE_VALVE
	/* Mount games */ {
		auto& games = limen::config["engine"]["ext"]["valve"]["games"];
		for ( const auto& uri : games ) ext::valve::mountGame( uri.get<limen::stl::string>() );
	}
	/* Load VPKs */ {
		auto& vpks = limen::config["engine"]["ext"]["valve"]["vpks"];
		for ( const auto& uri : vpks ) ext::valve::mountVpk( uri.get<limen::stl::string>() );
		ext::valve::mountItems(); // valve-item://<class>.json: Source's items as descriptions
	}
#endif
#if LIMEN_USE_LGS
	ext::lgs::mountObjects(); // dark-object://<id>.json: the Dark games' archetypes (a projectile) as descriptions
#endif

	/* Create initial scene (kludge) */ {
		limen::Scene& scene = limen::instantiator::instantiate<limen::Scene>();
		limen::scene::scenes.emplace_back(&scene);
	}

	limen::load( limen::config );

	// the renderer: the launch request, else engine.renderer, else vulkan if built in
	{
		auto& configured = limen::config["engine"]["renderer"];
		const bool asked = !limen::rendererRequested.empty() || configured.is<limen::stl::string>();
		const limen::stl::string name = !limen::rendererRequested.empty() ? limen::rendererRequested : configured.as<limen::stl::string>( "vulkan" );
		if ( !limen::renderer::select( name ) && asked ) LIMEN_MSG_ERROR( "renderer `{}` is not built in, using `{}`", name, limen::renderer::backend->name );
		limen::config["engine"]["renderer"] = limen::renderer::backend->name; // the one actually drawing
	}
	// renderer settings: the size is the engine's, the rest its backend's
	::configureRenderer( true );
	::declareSettings();

	/* Init controllers */ {
		spec::controller::initialize();
	}

#if LIMEN_USE_LUA
	/* Lua */ {
		auto& configLuaJson = limen::config["engine"]["ext"]["lua"];

		ext::lua::main = limen::io::root + "/scripts/main.lua";

		ext::lua::enabled = configLuaJson["enabled"].as(ext::lua::enabled);
		ext::lua::main = configLuaJson["main"].as(ext::lua::main);
		for ( const auto& [ key, value ] : configLuaJson["modules"].items() ) ext::lua::modules[key] = value.as<limen::stl::string>();
		ext::lua::initialize();
	}
#endif

#if LIMEN_USE_OPENAL || LIMEN_ENV_DREAMCAST
	/* Initialize OpenAL */ if ( !limen::audio::muted ) {
		ext::al::initialize();
	}
#endif

	/* Initialize Vulkan/OpenGL */ {
		limen::renderer::initialize();
		limen::profile::nameThread( limen::thread::mainThreadName );
		limen::gui::initialize();
		limen::inputs::initialize();
		limen::editor::initialize();
	}

	limen::thread::Thread& threadMain = limen::thread::get(limen::thread::mainThreadName);
#if LIMEN_USE_FREETYPE
	{
		ext::freetype::initialize();
	}
#endif
#if LIMEN_USE_DISCORD
	/* Discord */ if ( ::config.engine.ext.discord.enabled ) {
		ext::discord::initialize();
	}
#endif
#if LIMEN_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::initialize();
	}
#endif
#if LIMEN_USE_VOLTA
	// after the renderer, so the arena takes what is left
	if ( ::config.engine.ext.volta.enabled ) {
		ext::volta::initialize( ::config.engine.ext.volta.launch );
		ext::volta::plan( ::config.engine.ext.volta.planner );
	}
	limen::console::registerCommand( "volta", "libvolta: `volta` status, `volta say <text>`, `volta speak <text>`, `volta plan on|off`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
		if ( arguments.empty() || arguments[0].empty() ) return ext::volta::status();
		limen::stl::string text;
		for ( size_t i = 1; i < arguments.size(); ++i ) text += ( i > 1 ? " " : "" ) + arguments[i];
		if ( arguments[0] == "plan" ) {
			ext::volta::plan( arguments.size() < 2 || arguments[1] != "off" );
			return ext::volta::status();
		}
		if ( arguments[0] == "say" ) {
			ext::json::Value body = ext::json::object();
			body["messages"][0]["role"] = "user";
			body["messages"][0]["content"] = text;
			body["max_tokens"] = 200;
			const auto id = ext::volta::chat( ext::json::encode( body ), []( const ext::volta::Result& result ) {
				LIMEN_MSG_INFO( "[volta] {} ({} prompt, {} cached, {} out, {:.0f} ms to first, {:.1f} tok/s): {}", result.finish, result.promptTokens, result.cachedTokens, result.completionTokens, result.ttft, result.rate, result.content );
			});
			return id ? FMT_FORMAT( "asked ({})", id ) : "not ready: " + ext::volta::status();
		}
		if ( arguments[0] == "speak" ) {
			pod::payloads::speech payload;
			payload.text = text;
			payload.play = true;
			limen::hook::call( "llm:VALL-E.synthesize", payload );
			return "speaking";
		}
		return "unknown: " + arguments[0];
	});
	// speech, the vall_e.cpp hook's: a line, `speaker` for a per-name voice, played and/or given to a sound:Emit hook as its waveform
	if ( ::config.engine.ext.volta.enabled ) limen::hook::add( "llm:VALL-E.synthesize", [&](pod::payloads::speech& speech){
		ext::json::Value body;
		body["input"] = speech.text;
		const auto play = speech.play;
		const auto callback = speech.callback;
		const auto speaker = speech.speaker;
		const bool queued = ext::volta::speak( ext::json::encode( body ), [play, callback]( bool ok, const pod::PCM& pcm, const limen::stl::string& error ) {
			if ( !ok ) { LIMEN_MSG_ERROR( "[volta] speech failed: {}", error ); return; }
			limen::thread::queue( limen::thread::mainThreadName, [pcm, play, callback]() {
				if ( callback != "" ) { limen::AudioEmitterBehavior::Emit emit; emit.waveform = pcm; limen::hook::call( callback, emit ); }
				if ( play ) {
					if ( !::speechAudio ) ::speechAudio = new ::SpeechAudio;
					auto& audio = *::speechAudio;
					if ( audio.initialized ) { limen::audio::stop( audio.source ); audio.source.alSource.set( AL_BUFFER, (ALint) 0 ); }
					if ( limen::audio::load( audio.clip, pcm ) ) {
						if ( !audio.initialized ) limen::audio::initialize( audio.source );
						audio.initialized = true;
						limen::audio::bind( audio.source, &audio.clip );
						limen::audio::play( audio.source );
					}
				}
			});
		}, speaker );
		if ( !queued && ext::volta::status().rfind( "failed", 0 ) == 0 ) LIMEN_MSG_WARNING( "[volta] no speech: {}", ext::volta::status() );
	});
#endif
	/* Add hooks */ {
		// a script or the console makes it even where nothing speaks
		limen::hook::declare<pod::payloads::speech>( "llm:VALL-E.synthesize" );
		limen::hook::add( "game:Scene.Load", [&](pod::payloads::sceneLoad& load){
			::sceneTransition.scene = load.scene;
			::sceneTransition.map = load.map;
			::sceneTransition.phase = 0;
		});
		limen::hook::add( "system:Quit", [&](){
			limen::ready = false;
		});
	}

	/* Initialize root scene*/ {
		::sceneTransition.scene = limen::config["engine"]["scenes"]["start"].as<limen::stl::string>( "" );
		::sceneTransition.phase = 0;
	}
	
	// engine.debug.tests: matching unit tests run once the start scene is loaded (as the console's `test` runs them in a running engine) and log
	// their report; for a console-less Dreamcast disc built with DC_TESTS=1
	{
		auto& debugJson = limen::config["engine"]["debug"];
		if ( debugJson.contains( "tests" ) && debugJson["tests"].is<limen::stl::string>() ) ::startupTests = debugJson["tests"].as<limen::stl::string>();
	}

	limen::ready = true;
	LIMEN_MSG_INFO("EXT took {} seconds to initialize", ::times.sys.elapsed().asDouble());
}

void LIMEN_API limen::tick() {
	//++limen::time::frame;

	static limen::thread::Thread& threadMain = limen::thread::get(limen::thread::mainThreadName);
#if LIMEN_THREAD_METRICS
	auto activeStart = std::chrono::high_resolution_clock::now();
#endif
	spec::controller::tick(); // the pads, before the binds read them
	limen::inputs::frame(); // after the window's events, client::tick
	// watchdog: a lost or hung device recreates the renderer; three losses in a minute give up
	if ( limen::renderer::lost() ) {
		static limen::stl::vector<std::chrono::steady_clock::time_point> losses;
		const auto now = std::chrono::steady_clock::now();
		losses.erase( std::remove_if( losses.begin(), losses.end(), [&]( const auto& t ) { return now - t > std::chrono::minutes( 1 ); } ), losses.end() );
		losses.emplace_back( now );
		if ( losses.size() >= 3 ) LIMEN_EXCEPTION( "renderer: {} lost its device {} times in a minute", limen::renderer::backend->name, losses.size() );
		limen::renderer::restart();
	}
	if ( limen::stl::string name; limen::renderer::restartAsked( name ) ) {
		const bool dedicated = limen::renderer::settings::experimental::dedicatedThread;
		limen::renderer::settings::experimental::dedicatedThread = false;
		::restartRenderer( name );
		limen::renderer::settings::experimental::dedicatedThread = dedicated;
	}
#if LIMEN_USE_VOLTA
	ext::volta::ready(); // installs its planner once the model is loaded
#endif
	{ LIMEN_PROFILE_ZONE("gui tick"); limen::gui::tick(); }

#if 1
	// skip the next tick to load the next scene to ensure nothing's happening
	if ( ::sceneTransition.phase >= 0 ) {
		auto target = ::sceneTransition.scene;
		auto map = ::sceneTransition.map;
		auto& phase = ::sceneTransition.phase;

		++phase;

	// might be necessary since i bluescreened with a dedicated thread
		limen::renderer::flush();
		limen::renderer::synchronize();

		if ( limen::renderer::settings::experimental::dedicatedThread ) {
			::requestDedicatedRenderThread = true;
			limen::renderer::settings::experimental::dedicatedThread = !limen::renderer::settings::experimental::dedicatedThread;
		}

		limen::scene::unload();
		limen::scene::load( target, "", map );

		::sceneTransition.phase = -1;
		if ( ::startupTests ) { LIMEN_MSG_INFO( "tests: {}", limen::unit_test::execute( *::startupTests, NULL, true ) ); ::startupTests.reset(); }
	
		limen::renderer::flush();
		limen::renderer::synchronize();

		limen::inputs::endFrame();
		return;
	}
#endif

#if LIMEN_USE_OPENVR
	/* OpenVR */ if ( ext::openvr::enabled ) {
		ext::openvr::tick();
	}
#endif
	/* Print Memory Pool Information */  {
		TIMER(1, limen::inputs::kbm::states::P ) {
			LIMEN_MSG_DEBUG_IN(Memory, "==== Memory Pool Information ====");
			::printPool( limen::memory_pool::global, "Global memory" );
			::printPool( limen::Entity::memoryPool, "Entity" );
			::printPool( limen::component::memoryPool, "Component" );
			::printPool( limen::userdata::memoryPool, "Userdata" );
		}
	}
	limen::profile::frame();
	// engine.debug.profile.every: profiler on from the start, zones logged and cleared every so many seconds; the Dreamcast has no console to ask
	// engine.debug.profile.counters: (the Dreamcast's) what the SH4's counter counts through each zone, one a report in turn (profile counter); its
	// pipeline's waits (on data, instructions, the FPU) and the instructions it issued unless said
	{
		static const double every = limen::settings::get( "engine.debug.profile.every" ).as<double>( 0.0 );
		static double last = -1.0;
		static ext::json::Built json; // JSON allocation and parse counts at the last report
		static limen::stl::vector<limen::stl::string> counters;
		static size_t counting = 0;
		const auto count = [&]() { if ( !counters.empty() ) limen::profile::command( "counter " + counters[counting++ % counters.size()] ); };
		if ( every > 0.0 ) {
			if ( last < 0.0 ) {
				const auto named = limen::settings::get( "engine.debug.profile.counters" );
				if ( named.isArray() ) for ( const auto& name : named ) counters.emplace_back( name.as<limen::stl::string>() );
				else if ( named.is<limen::stl::string>() ) counters.emplace_back( named.as<limen::stl::string>() );
			#if LIMEN_ENV_DREAMCAST
				else counters = { "data stalls", "instruction stalls", "fpu stalls", "instructions" };
			#endif
				count();
				limen::profile::command( "start" ); last = limen::time::current; json = ext::json::built();
			}
			else if ( limen::time::current - last >= every ) {
				last = limen::time::current;
				LIMEN_MSG_INFO( "profile (the last {} s):\n{}\n{}", every, limen::profile::command( "summary" ), limen::profile::command( "behaviors" ) );
			#if LIMEN_USE_LUA
				if ( ext::lua::enabled ) LIMEN_MSG_INFO( "lua heap: {} KiB", ext::lua::state.memory_used() / 1024 );
			#endif
				if ( limen::renderer::backend ) LIMEN_MSG_INFO( "renderer: {}", limen::renderer::describe() );
				const auto now = ext::json::built();
				LIMEN_MSG_INFO( "json: {} allocations, {} parses", now.allocations - json.allocations, now.parses - json.parses );
				json = now;
				count();
				limen::profile::command( "reset" );
			}
		}
	}
	/* Demo: a playing demo poses the player and its bodies before the step */ {
		LIMEN_PROFILE_ZONE("demo tick");
		limen::demo::tick();
	}
	/* Update physics timer */ {
		// to-do: add setting to either run in main thread or defer to a background thread
		LIMEN_PROFILE_ZONE("physics tick");
		limen::physics::tick();
	}
	/* What the collisions sound like (the last steps': async ones were joined last frame, the next start after the scene tick) */ if ( !limen::scene::scenes.empty() ) {
		LIMEN_PROFILE_ZONE("collision sounds");
		limen::graph::soundCollisions( limen::physics::getWorld() );
	}
	/* Update entities */ {
		LIMEN_PROFILE_ZONE("scene tick");
		limen::scene::tick();
	}
	/* A loaded save's records, given as their entities come in */ {
		limen::save::tick();
	}
	/* Start the async physics steps (they run while the renderer ticks) */ {
		LIMEN_PROFILE_ZONE("physics dispatch");
		limen::physics::dispatch();
	}

	/* Tick Main Thread Queue */ {
		LIMEN_PROFILE_ZONE("main thread queue");
		limen::thread::process( threadMain );
	}
#if LIMEN_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::tick();
	}
#endif
	/* Update vulkan */ {
		LIMEN_PROFILE_ZONE("renderer tick");
		limen::renderer::tick();
	}
	/* Wait for the async physics steps and present their result */ {
		LIMEN_PROFILE_ZONE("physics join");
		limen::physics::join();
	}

#if LIMEN_USE_DISCORD
	/* Discord */ if ( ::config.engine.ext.discord.enabled ) {
		ext::discord::tick();
	}
#endif
#if LIMEN_USE_LUCID
	/* lucid: what the PC asked of the program (its stop is a quit) */ if ( ext::lucid::linked ) {
		ext::lucid::tick();
	}
#endif
	{ LIMEN_PROFILE_ZONE("editor tick"); limen::editor::tick(); }
	
	// frees queued deletions; always on: nothing else frees them, and freeing at once frees what a frame still draws
	TIMER( ::config.engine.gc.every ) {
		size_t collected = limen::instantiator::collect();
		if ( collected > 0 && ::config.engine.gc.announce ) LIMEN_MSG_DEBUG_IN(Memory, "GC collected {} unused entities", (int) collected);
	}
#if LIMEN_THREAD_METRICS
	// Mark the end of active work and the start of idle/sleep time
	auto idleStart = std::chrono::high_resolution_clock::now();
#endif

#if !LIMEN_ENV_DREAMCAST
	if ( limen::frameLimiter > 0 ) {
		static auto nextFrameTime = std::chrono::steady_clock::now();
		
		double limiterMs = limen::frameLimiter * 1000.0;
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

	auto& controller = limen::scene::current().getPlayer();
	if ( ::requestDedicatedRenderThread && controller.name() == "Player" ) {
		::requestDedicatedRenderThread = false;
		limen::renderer::settings::experimental::dedicatedThread = true;
		LIMEN_MSG_DEBUG_IN(Render, "Dedicated render requested");
	}
#endif

#if LIMEN_THREAD_METRICS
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
			LIMEN_MSG_DEBUG_IN(Engine, "System: {:.3f} ms/frame | Time: {:.3f} | Frames: {} | FPS: {:.3f}", (time * 1000.0 / ::times.frames), time, ::times.frames, ::times.frames / time);
		#if LIMEN_ENV_DREAMCAST
			DC_STATS();
		#endif

			::times.frames = 0;
		}
	}
	limen::inputs::endFrame(); // unhides keys a keyboard holder hid this frame
}
void LIMEN_API limen::render() {
	if ( limen::scene::scenes.empty() ) return;

	if ( ::sceneTransition.phase >= 0 ) {
		return;
	}

#if LIMEN_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::render();
	}
#endif
#if LIMEN_USE_OPENVR
	{
		ext::openvr::synchronize();
	}
#endif
	/* Render scene */ {
	//	limen::renderer::tick();
		LIMEN_PROFILE_ZONE("render");
		limen::renderer::render();
	}
}
void LIMEN_API limen::terminate() {
	/* Kill threads */ {
		limen::thread::terminate();
	}
	/* Terminate controllers */ {
		spec::controller::terminate();
	}
#if LIMEN_USE_VALL_E
	if ( ::config.engine.ext.vall_e.enabled ) {
		ext::vall_e::terminate();
	}
#endif
#if LIMEN_USE_VOLTA
	ext::volta::terminate();
#endif
	limen::editor::terminate();
#if LIMEN_USE_ULTRALIGHT
	/* Ultralight-UX */ if ( ::config.engine.ext.ultralight.enabled ) {
		ext::ultralight::terminate();
	}
#endif
#if LIMEN_USE_OPENVR
	/* OpenVR */ if ( ext::openvr::enabled ) {
		ext::openvr::terminate();
	}
#endif
	{
		limen::hook::removeAll();
	}
#if LIMEN_USE_LUA
	{
		ext::lua::terminate();
	}
#endif
#if LIMEN_USE_FREETYPE
	{
		ext::freetype::terminate();
	}
#endif
	{
		limen::scene::destroy(); // each scene's graph components with it
	}
	/* Garbage collection: until nothing is left (freeing one takes out what was still under it) */ {
		size_t collected = 0;
		for ( size_t freed; ( freed = limen::instantiator::collect( true ) ) > 0; ) collected += freed;
		if ( collected > 0 && ::config.engine.gc.announce ) LIMEN_MSG_DEBUG_IN(Memory, "GC collected {} unused entities", (int) collected);
	}

	/* Close vulkan */ {
		limen::renderer::flush();
		limen::renderer::synchronize();

		limen::gui::terminate();
		limen::renderer::destroy();
	}

	::destroySpeech(); // its source and clip close while the OpenAL context is still there
	#if LIMEN_USE_OPENAL || LIMEN_ENV_DREAMCAST
		/* Initialize OpenAL */ if ( !limen::audio::muted ) {
			ext::al::destroy();
		}
	#endif

	/* Destroy memory pools */ {
		/* The null entity is a static: if its components outlive this point, ~Component runs them at exit —
		 * after the userdata/component pools are gone and possibly after the userdata trait registry has
		 * statically destructed (call through a null trait::destructor). Deterministically empty it here. */
		limen::Entity::null.destroyComponents();
		limen::memory_pool::destroy( limen::component::memoryPool );
		limen::memory_pool::destroy( limen::userdata::memoryPool );
		limen::memory_pool::destroy( limen::Entity::memoryPool );

		// do NOT destroy limen::memory_pool::global here. Engine-wide statics (the log history, console maps, ...)
		// keep allocating through limen::Allocator after this point — and destroy() only zeroes size/memory, leaving
		// the buddy free-lists/bitset pointing into the freed arena. The very next LIMEN_MSG_* would allocate from
		// that corpse (segfault or an endless free-list walk). Let it be statically destructed instead.
	}

	/* Print system stats */ {
		::times.total.time = ::times.sys.elapsed().asDouble();
		LIMEN_MSG_DEBUG_IN(Engine, "System: Total Time: {} | Total Frames: {} | Average FPS: {}", ::times.total.time, ::times.total.frames, ::times.total.frames / ::times.total.time);
	}

	/* Flush input buffer */ {
		if ( ::io.output ) {
			fputs( ::io.input.c_str(), ::io.output ); fputc( '\n', ::io.output );
			for ( const auto& str : limen::io::logHistory() ) { fputs( str.c_str(), ::io.output ); fputc( '\n', ::io.output ); }
			fprintf( ::io.output, "\nTerminated after %g seconds\n", ::times.sys.elapsed().asDouble() );
			fclose( ::io.output );
			::io.output = NULL;
		}
	}
}