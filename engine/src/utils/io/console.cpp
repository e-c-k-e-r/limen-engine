#include <limen/utils/io/fmt.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/socket.h>
#include <limen/utils/hook/hook.h>

#include <limen/engine/ext.h>
#include <limen/engine/settings/settings.h>

#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/demo/demo.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/controller.h>
#include <limen/spec/controller/dreamcast.h>
#include <limen/utils/time/time.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/window/window.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/image/image.h>
#include <limen/ext/json/json.h>
#include <limen/ext/lucid/lucid.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <iostream>
#include <fstream>
#include <functional>
#include <ctime>
#include <cstdlib>
#include <cctype>
#if LIMEN_ENV_LINUX
	// to-do: for windows too
	#include <poll.h>
#endif
#include <unistd.h>
#include <errno.h>

limen::stl::unordered_map<limen::stl::string, limen::console::Command> limen::console::commands;
limen::stl::vector<limen::stl::string> limen::console::log;
limen::stl::vector<limen::stl::string> limen::console::history;

namespace {
	struct QueuedLine {
		size_t transport; // (0: stdin, then the socket's clients, and lucid's link)
		limen::stl::string line;
	};
	constexpr size_t LUCID_TRANSPORT = SIZE_MAX;
	struct Session {
		std::atomic<bool> running = false;
		bool eof = false;
		bool eofAnnounced = false;
		uint64_t commandId = 0;
		std::mutex mutex;
		limen::stl::vector<QueuedLine> queue;
	};
	Session* session = nullptr; // intentionally leaked so the reader thread never touches freed memory

	limen::stl::string trimmed( const limen::stl::string& str ) {
		size_t start = str.find_first_not_of( " \t" );
		if ( start == limen::stl::string::npos ) return "";
		return str.substr( start, str.find_last_not_of( " \t" ) - start + 1 );
	}

	bool commandFailed( const limen::stl::string& output ) {
		static const limen::stl::vector<limen::stl::string> failurePrefixes = { "Unknown command:", "Lua error:", "invalid invocation", "error:" };
		for ( auto& prefix : failurePrefixes ) if ( output.starts_with( prefix ) ) return true;
		return false;
	}

#if LIMEN_USE_LUA
	constexpr int luaJsonMaxDepth = 4;
	constexpr size_t luaJsonMaxChildren = 64;

	ext::json::Value luaNodeToJson( sol::object object, int depth, limen::stl::vector<const void*>& lineage ) {
		switch ( object.get_type() ) {
			case sol::type::boolean: return ext::json::Value( object.as<bool>() );
			case sol::type::number: return ext::json::Value( object.as<double>() );
			case sol::type::string: return ext::json::Value( object.as<limen::stl::string>() );
			case sol::type::table: {
				sol::table table = object.as<sol::table>();
				if ( depth >= luaJsonMaxDepth ) return ext::json::Value( "<table depth-limit>" );
				const void* id = table.pointer();
				for ( auto* seen : lineage ) if ( seen == id ) return ext::json::Value( "<table cycle>" );
				lineage.emplace_back( id );

				// array when keys are exactly 1..n, object of string keys otherwise (same dance as lua.cpp's encodeNode)
				ext::json::Value json;
				bool isArray = true;
				size_t expectedIndex = 1;
				for ( auto& kv : table ) {
					if ( kv.first.get_type() != sol::type::number || kv.first.as<size_t>() != expectedIndex++ ) { isArray = false; break; }
				}
				size_t emitted = 0;
				if ( isArray ) {
					for ( auto& kv : table ) {
						if ( emitted++ >= luaJsonMaxChildren ) { json.emplace_back( "<children truncated>" ); break; }
						json.emplace_back( luaNodeToJson( kv.second, depth + 1, lineage ) );
					}
				} else {
					for ( auto& kv : table ) {
						if ( emitted++ >= luaJsonMaxChildren ) { json["<children>"] = "<children truncated>"; break; }
						if ( kv.first.get_type() != sol::type::string ) continue;
						json[ kv.first.as<limen::stl::string>() ] = luaNodeToJson( kv.second, depth + 1, lineage );
					}
				}

				lineage.pop_back();
				return json;
			} break;
			default: return ext::json::Value();
		}
	}
	limen::stl::string luaObjectToString( sol::object object ) {
		switch ( object.get_type() ) {
			case sol::type::boolean: return object.as<bool>() ? "true" : "false";
			case sol::type::number: return FMT_FORMAT( "{}", object.as<double>() ); // fmt shortens 42.0 to "42"
			case sol::type::string: return object.as<limen::stl::string>();
			case sol::type::table: {
				limen::stl::vector<const void*> lineage;
				return ext::json::encode( luaNodeToJson( object, 0, lineage ) );
			} break;
			default: return "<unsupported>";
		}
	}

	constexpr int rpcJsonMaxDepth = 8;
	constexpr size_t rpcMaxArgs = 64;

	sol::object jsonToLua( const ext::json::Value& json, int depth ) {
		if ( json.is_null() ) return sol::make_object( ext::lua::state, sol::lua_nil );
		if ( json.is_boolean() ) return sol::make_object( ext::lua::state, json.as<bool>() );
		if ( json.is_number() ) return sol::make_object( ext::lua::state, json.as<double>() );
		if ( json.is_string() ) return sol::make_object( ext::lua::state, json.as<limen::stl::string>() );
		if ( depth >= rpcJsonMaxDepth ) return sol::make_object( ext::lua::state, "<json depth-limit>" );
		if ( json.is_array() ) {
			sol::table table = ext::lua::state.create_table();
			for ( size_t index = 0; index < json.size(); ++index ) table[ index + 1 ] = jsonToLua( json[index], depth + 1 );
			return table;
		}
		if ( json.is_object() ) {
			sol::table table = ext::lua::state.create_table();
			for ( const auto& [ key, value ] : json.items() ) table[ key ] = jsonToLua( value, depth + 1 );
			return table;
		}
		return sol::make_object( ext::lua::state, sol::lua_nil );
	}

	sol::protected_function rpcInvoker() {
		static sol::protected_function invoker = [ & ]() -> sol::protected_function {
			auto loaded = ext::lua::state.safe_script( "local spread = table.unpack or unpack\nreturn function(fn, args) return fn( spread( args, 1, args.n ) ) end", sol::script_pass_on_error );
			if ( !loaded.valid() ) return sol::protected_function();
			return sol::protected_function( loaded );
		}();
		return invoker;
	}
#endif

	// runs a snippet through the lua state and marshals the first returned value into the response
	limen::stl::string runLua( const limen::stl::string& code ) {
		if ( code.empty() ) return "invalid invocation: lua '<code>'";
	#if LIMEN_USE_LUA
		auto result = ext::lua::state.safe_script( code, sol::script_pass_on_error );
		if ( !result.valid() ) {
			sol::error err = result;
			return "Lua error: " + limen::stl::string( err.what() );
		}
		if ( result.return_count() < 1 ) return "Lua executed";
		sol::object returned = result; // first return value; same conversion lua.cpp's hook binds use
		if ( returned.get_type() == sol::type::lua_nil ) return "Lua executed";
		return luaObjectToString( returned );
	#else
		return "lua is not available in this build";
	#endif
	}

	limen::stl::string dumpSceneJson() {
		ext::json::Value scenesJson = ext::json::array();
		bool truncated = false;
		size_t listed = 0;
		for ( limen::Scene* scene : limen::scene::scenes ) {
			if ( !scene ) continue;
			ext::json::Value sceneJson;
			sceneJson["name"] = scene->name();
			ext::json::Value entitiesJson = ext::json::array();
			std::function<void( limen::Entity*, int )> visit = [&]( limen::Entity* entity, int depth ) {
				if ( listed >= 200 ) { truncated = true; return; }
				++listed;
				ext::json::Value entityJson;
				entityJson["name"] = limen::string::toString( *entity );
				entityJson["depth"] = (double)depth;
				if ( entity->hasComponent<pod::Transform<>>() ) {
					pod::Transform<> t = limen::transform::flatten( entity->getComponent<pod::Transform<>>() );
					entityJson["location"] = limen::string::toString( t.position ) + " " + limen::string::toString( t.orientation );
				}
				entitiesJson.emplace_back( entityJson );
			};
			scene->process( visit, 1 );
			sceneJson["entities"] = entitiesJson;
			scenesJson.emplace_back( sceneJson );
		}
		ext::json::Value dump;
		dump["currentScene"] = limen::scene::scenes.empty() ? "none" : limen::scene::current().name();
		dump["scenes"] = scenesJson;
		dump["truncated"] = truncated;
		return ext::json::encode( dump );
	}

	// push event stream
	limen::stl::vector<limen::stl::string> watchPatterns;
	limen::stl::unordered_map<limen::hashed_string, limen::stl::string> hookNameTexts;
	bool pushingEvents = false; // re-entrancy guard

	void internHookName( const limen::stl::string& name ) {
		hookNameTexts[ name ] = name;
	}

	// a described payload's properties as "payload", through its table; another, none
	limen::stl::string buildEventPush( const limen::stl::string& name, const pod::Hook::userdata_t& payload ) {
		ext::json::Value event;
		event["event"] = name;
		event["frame"] = (uint64_t)limen::time::frame;
		event["time"] = (double)limen::time::current;
		ext::json::Value fields;
		if ( limen::hook::toJson( payload, fields ) ) event["payload"] = fields;
		return ext::json::encode( event );
	}

	void pushEvent( const limen::stl::string& name, const pod::Hook::userdata_t& payload ) {
		if ( pushingEvents ) return;
		pushingEvents = true;
		limen::stl::string json = buildEventPush( name, payload );
		LIMEN_MSG_INFO( "@ {}", json );
		limen::io::socket::broadcast( FMT_FORMAT( "@ {}\n", json ) );
		ext::lucid::write( FMT_FORMAT( "@ {}\n", json ) );
		pushingEvents = false;
	}

	void dispatchLine( const QueuedLine& entry ) {
		auto output = limen::console::execute( entry.line );
		if ( !output.empty() ) LIMEN_MSG_INFO("Console: {}", output);
		
		// machine-parseable reply
		ext::json::Value reply;
		reply["ok"] = !commandFailed( output );
		reply["output"] = output;
		uint64_t id = ++session->commandId;
		if ( entry.transport == 0 ) {
			LIMEN_MSG_INFO("#{} {}", id, ext::json::encode( reply ) );
		}
		else if ( entry.transport == LUCID_TRANSPORT ) ext::lucid::write( FMT_FORMAT( "#{} {}\n", id, ext::json::encode( reply ) ) );
		else limen::io::socket::send( entry.transport - 1, FMT_FORMAT( "#{} {}\n", id, ext::json::encode( reply ) ) );
	}

	// registered from limen::console::initialize() when limen::headless || limen::socketRequested (names/descriptions/replies are the old client-side ones)
	void initializeAgenticCommands() {
		limen::console::registerCommand( "lua", "Executes a Lua snippet in the engine state; responds with the first returned value", [&]( const limen::stl::string& code ) -> limen::stl::string {
			return runLua( code );
		});
		// to-do: should probably instead map through the VFS (requires the interfacer to mount its scratchspace as a VFS first)
		limen::console::registerCommand( "exec", "Runs a Lua file from the raw filesystem", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string path = trimmed( arguments );
			if ( path.empty() ) return "invalid invocation: exec <file>";

			FILE* file = fopen( path.c_str(), "rb" );
			if ( !file ) return "error: cannot read file: " + path;
			limen::stl::string code;
			char chunk[4096];
			for ( size_t got; ( got = fread( chunk, 1, sizeof chunk, file ) ) > 0; ) code.append( chunk, got );
			fclose( file );
			if ( code.empty() ) return "error: file is empty: " + path;
			return runLua( code );
		});

		limen::console::registerCommand( "test", "Runs the unit tests whose name contains the argument (all when empty) and reports the failures", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			return limen::unit_test::execute( trimmed( arguments ) );
		});

		limen::console::registerCommand( "renderer", "The renderer: `renderer` (which), `renderer restart [name]` (made again at the next frame, as that one if named: a swap), `renderer lose` (as if its device were lost: the watchdog makes it again)", [&]( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			if ( arguments.empty() || arguments[0].empty() ) return limen::renderer::backend->name;
			if ( arguments[0] == "lose" ) return limen::renderer::lose() ? FMT_FORMAT( "{}'s device taken for lost", limen::renderer::backend->name ) : FMT_FORMAT( "{} cannot lose its device", limen::renderer::backend->name );
			if ( arguments[0] != "restart" ) return "error: `renderer restart [name]`";
			const limen::stl::string name = arguments.size() > 1 ? arguments[1] : "";
			limen::renderer::restart( name );
			return FMT_FORMAT( "{} made again as {} at the next frame", limen::renderer::backend->name, name.empty() ? limen::stl::string( limen::renderer::backend->name ) : name );
		});

		limen::console::registerCommand( "assets", "The asset map: `assets` (how many entries), `assets <text>` (the names that contain it); `assets convert <folder>` (what the Dreamcast reads of every image and sound under it, into cache://)", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			const auto filter = trimmed( arguments );
			if ( filter.starts_with( "convert " ) ) {
				const auto folder = trimmed( filter.substr( 8 ) );
				return FMT_FORMAT( "{}: {} images and sounds as the Dreamcast reads them", folder, limen::asset::convertAll( folder ) );
			}
			limen::stl::vector<limen::stl::string> names;
			size_t count = 0;
			{
				std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
				count = limen::asset::map.size();
				if ( !filter.empty() ) for ( const auto& [ name, _ ] : limen::asset::map ) if ( name.find( filter ) != limen::stl::string::npos ) names.emplace_back( name );
			}
			std::sort( names.begin(), names.end() );
			if ( names.size() > 200 ) names.resize( 200 );
			names.insert( names.begin(), FMT_FORMAT( "{} assets", count ) );
			return limen::string::join( names, "\n" );
		});

		limen::console::registerCommand( "profile", "In-engine profiler: profile start|stop|reset|summary|counters|allocations|behaviors|frames|dump [path]|hitch <ms> [file]: frames over <ms> written with each thread's zones through them (hitch off)", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			return limen::profile::command( arguments );
		});

		limen::console::registerCommand( "status", "Engine status readout (key=value)", [&]()->limen::stl::string{
			static size_t lastFrame = 0;
			static double lastTime = 0;
			double fps = limen::time::delta > 0 ? 1.0 / limen::time::delta : 0;
			double msPerFrame = limen::time::delta * 1000.0;
			if ( lastTime > 0 && limen::time::current > lastTime && limen::time::frame > lastFrame ) {
				double elapsed = limen::time::current - lastTime;
				double frames = (double)( limen::time::frame - lastFrame );
				fps = frames / elapsed;
				msPerFrame = elapsed / frames * 1000.0;
			}
			lastFrame = limen::time::frame;
			lastTime = limen::time::current;

			size_t entityCount = 0;
			for ( limen::Scene* scene : limen::scene::scenes ) if ( scene ) entityCount += scene->getGraph().size();
			limen::stl::string sceneName = limen::scene::scenes.empty() ? "none" : limen::scene::current().name();
			size_t bodyCount = 0;
			if ( !limen::scene::scenes.empty() && limen::scene::current().hasComponent<limen::physics::World>() ) bodyCount = limen::scene::current().getComponent<limen::physics::World>().bodies.size();

			limen::stl::string state = "running";
			if ( limen::paused ) state = limen::stepBudget > 0 ? FMT_FORMAT( "stepping={}", limen::stepBudget ) : "paused";

			return FMT_FORMAT( "frame={} fps={:.2f} ms/frame={:.3f} entities={} bodies={} scene={} {} state={}", limen::time::frame, fps, msPerFrame, entityCount, bodyCount, sceneName, limen::renderer::describe(), state );
		});

		// time control
		limen::console::registerCommand( "pause", "Freezes simulation & rendering (I/O stays responsive); 'step' or 'resume' to continue", [&]()->limen::stl::string{
			limen::paused = true;
			return "paused";
		});
		limen::console::registerCommand( "resume", "Resumes simulation & rendering after pause/step", [&]()->limen::stl::string{
			limen::paused = false;
			limen::stepBudget = 0;
			return "running";
		});
		limen::console::registerCommand( "step", "Advances n frames (default 1) while paused, then re-pauses", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			uint32_t frames = 1;
			limen::stl::string arg = trimmed( arguments );
			if ( !arg.empty() ) {
				uint64_t parsed = 0;
				for ( char c : arg ) {
					if ( c < '0' || c > '9' ) return "invalid invocation: step [n]";
					parsed = parsed * 10 + ( c - '0' );
					if ( parsed > 1000000 ) return "invalid invocation: step [n]";
				}
				frames = (uint32_t)parsed;
			}
			limen::paused = true;
			limen::stepBudget = frames;
			return FMT_FORMAT( "stepping={}", frames );
		});
		limen::console::registerCommand( "speed", "Frame pacing multiplier vs refresh rate: 1.0 = 60fps-ish, 0 = unthrottled (fastest sim), 2 = 2x, 0.5 = half", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			if ( arg.empty() ) return "invalid invocation: speed <multiplier>";
			char* end = nullptr;
			double multiplier = std::strtod( arg.c_str(), &end );
			if ( !end || *end != '\0' || multiplier < 0.0 ) return "invalid invocation: speed <multiplier>";
			size_t refreshRate = limen::settings::get( "window.refresh rate" ).as<size_t>( 60 );
			limen::frameLimiter = multiplier > 0 ? 1.0 / ( (double)refreshRate * multiplier ) : 0.0f;
			return FMT_FORMAT( "limiter={:.6f} ({} fps target)", limen::frameLimiter, multiplier > 0 ? (double)refreshRate * multiplier : 0.0 );
		});

		limen::console::registerCommand( "log", "Debug log categories: log (list them) | log <category|all> on|off", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			auto words = limen::string::split( trimmed( arguments ), " " );
			if ( words.empty() || words[0].empty() ) return limen::io::describeCategories();
			if ( words.size() != 2 || ( words[1] != "on" && words[1] != "off" ) || !limen::io::setCategory( words[0], words[1] == "on" ) ) return "invalid invocation: log <category|all> on|off";
			return limen::io::describeCategories();
		});

		limen::console::registerCommand( "entities", "Lists entities (name + location); entities [max], default 100", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			size_t cap = 100;
			limen::stl::string arg = trimmed( arguments );
			if ( !arg.empty() ) {
				size_t parsed = 0;
				for ( char c : arg ) {
					if ( c < '0' || c > '9' ) return "invalid invocation: entities [max]";
					parsed = parsed * 10 + ( c - '0' );
				}
				cap = parsed;
			}

			limen::stl::vector<limen::stl::string> lines;
			size_t total = 0;
			std::function<void( limen::Entity*, int )> visit = [&]( limen::Entity* entity, int depth ) {
				++total;
				if ( lines.size() >= cap ) return;
				limen::stl::string indent = ""; for ( auto i = 1; i < depth; ++i ) indent += "\t";
				limen::stl::string location = "";
				if ( entity->hasComponent<pod::Transform<>>() ) {
					pod::Transform<> t = limen::transform::flatten( entity->getComponent<pod::Transform<>>() );
					location = limen::string::toString( t.position ) + " " + limen::string::toString( t.orientation );
				}
				lines.emplace_back( FMT_FORMAT( "{}{} {}", indent, limen::string::toString( *entity ), location ) );
			};
			for ( limen::Scene* scene : limen::scene::scenes ) {
				if ( !scene ) continue;
				lines.emplace_back( FMT_FORMAT( "Scene: {}", scene->name() ) );
				scene->process( visit, 1 );
			}
			if ( total > lines.size() ) lines.emplace_back( FMT_FORMAT( "truncated: {} of {} entities listed", lines.size(), total ) );
			return limen::string::join( lines, "\n" );
		});

		// the json dump supersedes the builtin graph dump when headless; registered after it, so a plain overwrite suffices
		limen::console::commands[ "scene" ] = {
			.description = "Dumps the current scene as JSON (scene names + entity names/locations, capped at 200 entities)",
			.callback = []( const limen::stl::string& ) -> limen::stl::string {
				return dumpSceneJson();
			},
		};

		// input injection
		limen::console::registerCommand( "key", "Sets a key state directly (key <name> down|up); headless it persists until set again, headful bufferInputs overwrites the states every frame", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			size_t space = arg.find( ' ' );
			if ( space == limen::stl::string::npos ) return "invalid invocation: key <name> down|up";
			limen::stl::string name = trimmed( arg.substr( 0, space ) );
			limen::stl::string state = trimmed( arg.substr( space + 1 ) );
			for ( auto& c : name ) c = (char)std::tolower( (unsigned char)c );
			bool down;
			if ( state == "down" ) down = true;
			else if ( state == "up" ) down = false;
			else return "invalid invocation: key <name> down|up";

			// surely there's a better way to do this......
			static const limen::stl::vector<std::pair<limen::stl::string, limen::inputs::state_t*>> keys = [](){
				using namespace limen::inputs::kbm::states;
				limen::stl::vector<std::pair<limen::stl::string, limen::inputs::state_t*>> table;
				const limen::stl::string letters = "QWERTYUIOPASDFGHJKLZXCVBNM";
				limen::stl::vector<limen::inputs::state_t*> letterStates = { &Q,&W,&E,&R,&T,&Y,&U,&I,&O,&P,&A,&S,&D,&F,&G,&H,&J,&K,&L,&Z,&X,&C,&V,&B,&N,&M };
				for ( size_t i = 0; i < letterStates.size(); ++i ) table.emplace_back( limen::stl::string( 1, (char)std::tolower( (unsigned char)letters[i] ) ), letterStates[i] );
				const std::pair<limen::stl::string, limen::inputs::state_t*> named[] = {
					{ "left", &Left }, { "right", &Right }, { "up", &Up }, { "down", &Down },
					{ "space", &Space }, { "enter", &Enter }, { "tab", &Tab }, { "escape", &limen::inputs::kbm::states::Escape }, { "backspace", &BackSpace },
					{ "shift", &LShift }, { "rshift", &RShift }, { "alt", &LAlt }, { "ralt", &RAlt },
					{ "ctrl", &LControl }, { "rctrl", &RControl }, { "lshift", &LShift }, { "lalt", &LAlt }, { "lctrl", &LControl },
					{ "insert", &Insert }, { "home", &Home }, { "end", &End }, { "pageup", &PageUp }, { "pagedown", &PageDown }, { "delete", &Delete },
					{ "tilde", &Tilde },
				};
				for ( auto& e : named ) table.emplace_back( e );
				limen::stl::vector<limen::inputs::state_t*> functionKeys = { &F1,&F2,&F3,&F4,&F5,&F6,&F7,&F8,&F9,&F10,&F11,&F12,&F13,&F14,&F15 };
				for ( size_t i = 0; i < functionKeys.size(); ++i ) table.emplace_back( FMT_FORMAT( "f{}", i + 1 ), functionKeys[i] );
				return table;
			}();
			for ( auto& entry : keys ) if ( entry.first == name ) {
				*entry.second = down;
				// and as the window's event, for whatever has the keyboard
				limen::inputs::Event event; event.type = limen::inputs::Event::KEY; event.pressed = down;
				const auto canonical = limen::inputs::nameToEnum( name );
				event.text = canonical ? limen::stl::string( canonical ) : name;
				limen::inputs::push( event );
				return FMT_FORMAT( "{}={}", name, down ? "down" : "up" );
			}
			return "error: unknown key: " + name;
		});
		limen::console::registerCommand( "type", "Types text as the window would (to whatever has the keyboard, e.g. the console): 'type <text>'", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::inputs::Event event; event.type = limen::inputs::Event::TEXT; event.text = arguments;
			limen::inputs::push( event );
			return "typed";
		});

		// mouse injection
		limen::console::registerCommand( "mouse", "Injects mouse input: 'mouse button <left|right|middle> down|up' sets a button state (persists until set again, like key), 'mouse move <x> <y>' warps the window's mouse position, 'mouse look <dx> <dy>' and 'mouse wheel <notches>' for a frame", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			size_t space = arg.find( ' ' );
			if ( space == limen::stl::string::npos ) return "invalid invocation: mouse button <left|right|middle> down|up | mouse move <x> <y>";
			limen::stl::string mode = trimmed( arg.substr( 0, space ) );
			limen::stl::string rest = trimmed( arg.substr( space + 1 ) );

			if ( mode == "button" ) {
				size_t cut = rest.find( ' ' );
				if ( cut == limen::stl::string::npos ) return "invalid invocation: mouse button <left|right|middle> down|up";
				limen::stl::string name = trimmed( rest.substr( 0, cut ) );
				limen::stl::string state = trimmed( rest.substr( cut + 1 ) );
				for ( auto& c : name ) c = (char)std::tolower( (unsigned char)c );
				bool down;
				if ( state == "down" ) down = true;
				else if ( state == "up" ) down = false;
				else return "invalid invocation: mouse button <left|right|middle> down|up";

				static const limen::stl::vector<std::pair<limen::stl::string, limen::inputs::state_t*>> buttons = {
					{ "left", &limen::inputs::kbm::states::Mouse1 }, { "right", &limen::inputs::kbm::states::Mouse2 }, { "middle", &limen::inputs::kbm::states::Mouse3 },
				};
				for ( auto& entry : buttons ) if ( entry.first == name ) {
					*entry.second = down;
					return FMT_FORMAT( "{}={}", name, down ? "down" : "up" );
				}
				return "error: unknown button: " + name;
			}

			if ( mode == "move" ) {
				size_t cut = rest.find( ' ' );
				if ( cut == limen::stl::string::npos ) return "invalid invocation: mouse move <x> <y>";
				auto parse = [ & ]( const limen::stl::string& token, int32_t& out ) -> bool {
					size_t i = ( !token.empty() && token.front() == '-' ) ? 1 : 0;
					if ( i >= token.size() ) return false;
					long long value = 0;
					for ( ; i < token.size(); ++i ) {
						if ( token[i] < '0' || token[i] > '9' ) return false;
						value = value * 10 + ( token[i] - '0' );
						if ( value > 2147483647 ) return false;
					}
					out = (int32_t)( token.front() == '-' ? -value : value );
					return true;
				};
				int32_t x = 0, y = 0;
				if ( !parse( trimmed( rest.substr( 0, cut ) ), x ) || !parse( trimmed( rest.substr( cut + 1 ) ), y ) ) return "invalid invocation: mouse move <x> <y>";
				if ( !limen::Window::get() ) return "error: no window"; // null window stores the position; getMousePosition reports it back
				limen::Window::get()->setMousePosition( { x, y } );
				auto position = limen::Window::get()->getMousePosition();
				return FMT_FORMAT( "mouse at {} {}", position.x, position.y );
			}

			// a look, for a frame: what a grabbed window's mouse moving dx, dy of its size gives
			if ( mode == "look" ) {
				const auto parts = limen::string::split( rest, " " );
				if ( parts.size() < 2 ) return "invalid invocation: mouse look <dx> <dy>";
				limen::inputs::look( { (float) std::atof( parts[0].c_str() ), (float) std::atof( parts[1].c_str() ) } );
				return "looked";
			}

			// the wheel turned, for a frame: notches, + away from you
			if ( mode == "wheel" ) {
				limen::inputs::wheel( (float) std::atof( rest.c_str() ) );
				return "wheeled";
			}
			return "invalid invocation: mouse button <left|right|middle> down|up | mouse move <x> <y> | mouse look <dx> <dy> | mouse wheel <notches>";
		});

		// a controller, as its backend would give it
		limen::console::registerCommand( "controller", "A controller's state, as a backend gives it (it persists until set again; a backend polling that port overwrites it): 'controller' (the connected ones), 'controller <port 0-3|left_hand|right_hand> <control> down|up|<value>|<x> <y>' (pad.south: 'controller 0 south down', 'controller 0 left_stick 0 1'; a pad given anything first is an Xbox-like one), 'controller <port> maple <capabilities>' (a Dreamcast pad of KallistiOS' capability bits, its binding set chosen by them: 0xfe060f00 the Dreamcast's own), 'controller <device> off'", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			namespace controller = limen::controller;
			const auto said = []( const pod::Controller& device ) {
				static const char* labels[] = { "xbox", "dreamcast", "playstation" };
				limen::stl::string text = FMT_FORMAT( "{}{} \"{}\": binding set {}, labels {}", controller::name( (controller::Kind) device.kind ), device.kind == controller::PAD ? FMT_FORMAT( " {}", device.port ) : "", (const char*) device.name, device.set[0] ? (const char*) device.set : "(the platform's)", labels[device.labels % 3] );
				limen::stl::string down, has;
				for ( const auto& control : controller::controls( (controller::Kind) device.kind ) ) {
					if ( !controller::has( device, control ) ) continue;
					has += " " + limen::stl::string( control.name );
					if ( control.axes == 2 ) { const auto at = controller::stick( device, control ); if ( at.x != 0 || at.y != 0 ) down += FMT_FORMAT( " {}=({:.2f},{:.2f})", control.name, at.x, at.y ); }
					else if ( control.axes == 1 && controller::value( device, control ) != 0 ) down += FMT_FORMAT( " {}={:.2f}", control.name, controller::value( device, control ) );
					if ( control.button && ( device.buttons & control.button ) ) down += " " + limen::stl::string( control.name );
				}
				return text + "\n  has:" + has + "\n  down:" + ( down.empty() ? " none" : down );
			};
			const auto parts = limen::string::split( trimmed( arguments ), " " );
			if ( parts.empty() || parts[0].empty() ) {
				limen::stl::string text;
				for ( const auto& device : controller::list() ) if ( device.connected ) text += said( device ) + "\n";
				return text.empty() ? "none connected" : text;
			}
			const auto which = limen::string::lowercase( parts[0] );
			pod::Controller* device = NULL;
			if ( which == controller::name( controller::LEFT_HAND ) ) device = &controller::at( controller::LEFT_HAND );
			else if ( which == controller::name( controller::RIGHT_HAND ) ) device = &controller::at( controller::RIGHT_HAND );
			else if ( which.size() == 1 && which[0] >= '0' && which[0] < '0' + (int) controller::PORTS ) device = &controller::at( controller::PAD, which[0] - '0' );
			else return "error: no controller is " + parts[0] + " (a pad's port 0-3, left_hand, right_hand)";
			if ( parts.size() < 2 ) return device->connected ? said( *device ) : "not connected";
			if ( parts[1] == "off" ) { controller::disconnect( *device ); return "off"; }
			if ( parts[1] == "maple" ) {
				if ( device->kind != controller::PAD || parts.size() < 3 ) return "invalid invocation: controller <port> maple <capabilities>";
				spec::dreamcast::controller::describe( *device, (uint32_t) std::strtoul( parts[2].c_str(), NULL, 0 ), "Dreamcast Controller" );
				return said( *device );
			}
			const auto* control = controller::find( (controller::Kind) device->kind, parts[1] );
			if ( !control ) return "error: a " + limen::stl::string( controller::name( (controller::Kind) device->kind ) ) + " has no " + parts[1];
			if ( parts.size() < 3 ) return "invalid invocation: controller <device> <control> down|up|<value>|<x> <y>";
			// first given anything: what such a device has (a pad an Xbox-like one, a hand all but the system button)
			if ( !device->connected ) {
				controller::disconnect( *device );
				device->connected = true;
				std::snprintf( device->name, sizeof( device->name ), "%s", "Console" );
				const uint32_t extras = controller::button::C | controller::button::Z | controller::button::D | controller::button::UP2 | controller::button::DOWN2 | controller::button::LEFT2 | controller::button::RIGHT2 | controller::button::SYSTEM;
				for ( const auto& c : controller::controls( (controller::Kind) device->kind ) ) {
					device->has |= c.button & ~extras;
					if ( c.axis >= 0 ) for ( uint8_t i = 0; i < c.axes; ++i ) device->analogs |= 1u << ( c.axis + i );
				}
				if ( device->kind == controller::PAD ) std::snprintf( device->set, sizeof( device->set ), "%s", "standard" );
			}
			if ( !controller::has( *device, *control ) ) return "error: this " + limen::stl::string( controller::name( (controller::Kind) device->kind ) ) + " has no " + control->name;
			const auto& state = parts[2];
			if ( state == "down" || state == "up" ) {
				if ( control->button ) device->buttons = state == "down" ? ( device->buttons | control->button ) : ( device->buttons & ~control->button );
				else if ( control->axes == 1 ) device->axes[control->axis] = state == "down" ? 1.0f : 0.0f;
			} else if ( control->axes == 2 ) {
				if ( parts.size() < 4 ) return "invalid invocation: controller <device> <stick> <x> <y>";
				device->axes[control->axis] = std::clamp( (float) std::atof( state.c_str() ), -1.0f, 1.0f );
				device->axes[control->axis + 1] = std::clamp( (float) std::atof( parts[3].c_str() ), -1.0f, 1.0f );
			} else if ( control->axes == 1 ) device->axes[control->axis] = std::clamp( (float) std::atof( state.c_str() ), 0.0f, 1.0f );
			else return "invalid invocation: a button is down or up";
			return said( *device );
		});

	#if LIMEN_USE_LUA
		// rpc registry
		{
			// to-do: migrate to ext::lua
			sol::table limen = ext::lua::state[ "limen" ].get_or_create<sol::table>();
			limen[ "rpc" ].get_or_create<sol::table>();
		}
		limen::console::registerCommand( "rpc", "Calls limen.rpc.<name> in the lua state (rpc <name> [jsonArray]); first return value marshalled like 'lua' does", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			size_t space = arg.find( ' ' );
			limen::stl::string name = space == limen::stl::string::npos ? arg : trimmed( arg.substr( 0, space ) );
			limen::stl::string jsonArg = space == limen::stl::string::npos ? "" : trimmed( arg.substr( space + 1 ) );
			if ( name.empty() ) return "invalid invocation: rpc <name> [jsonArray]";
			if ( jsonArg.size() > limen::io::socket::maxLineBytes ) return "error: payload too large";

			ext::json::Value decoded;
			if ( !jsonArg.empty() ) {
				if ( jsonArg.front() != '[' ) return "invalid invocation: rpc <name> [jsonArray]";
				if ( !ext::json::Value::accept( jsonArg ) ) return "error: invalid json payload"; // decode() would abort on garbage (JSON_NOEXCEPTION)
				ext::json::decode( decoded, jsonArg );
			}
			const ext::json::Value& argsJson = decoded;
			if ( !jsonArg.empty() && !argsJson.is_array() ) return "invalid invocation: rpc <name> [jsonArray]";
			if ( argsJson.size() > rpcMaxArgs ) return FMT_FORMAT( "error: too many rpc arguments (max {})", rpcMaxArgs );

			sol::table registry = ext::lua::state[ "limen" ].get_or_create<sol::table>()[ "rpc" ].get_or_create<sol::table>();
			sol::object entry = registry.get<sol::object>( name );
			if ( entry.get_type() == sol::type::lua_nil ) return FMT_FORMAT( "error: no rpc '{}'", name );
			if ( entry.get_type() != sol::type::function ) return FMT_FORMAT( "error: rpc '{}' is not callable", name );

			sol::protected_function invoker = rpcInvoker();
			if ( !invoker.valid() ) return "error: rpc invoker unavailable (lua state not initialized)";

			sol::table args = ext::lua::state.create_table();
			size_t count = 0;
			for ( size_t index = 0; index < argsJson.size(); ++index ) { args[ index + 1 ] = jsonToLua( argsJson[index], 0 ); ++count; }
			args[ "n" ] = count;

			auto result = invoker( entry, args );
			if ( !result.valid() ) {
				sol::error err = result;
				return "Lua error: " + limen::stl::string( err.what() );
			}
			if ( result.return_count() < 1 ) return "Lua executed";
			sol::object returned = result;
			if ( returned.get_type() == sol::type::lua_nil ) return "Lua executed";
			return luaObjectToString( returned );
		});
	#endif

		limen::console::registerCommand( "event", "Fires a hook (event <hookName> [json]): the JSON made into what its hooks take through its property table; none for a hook that takes nothing, or that no hook says what it takes of", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			size_t space = arg.find( ' ' );
			limen::stl::string name = space == limen::stl::string::npos ? arg : trimmed( arg.substr( 0, space ) );
			limen::stl::string jsonArg = space == limen::stl::string::npos ? "" : trimmed( arg.substr( space + 1 ) );
			if ( name.empty() ) return "invalid invocation: event <hookName> [json]";
			internHookName( name ); // hash-keyed dispatch forgets the text; the push stream needs it
			if ( jsonArg.size() > limen::io::socket::maxLineBytes ) return "error: payload too large";

			ext::json::Value payloadJson;
			if ( !jsonArg.empty() ) {
				if ( !ext::json::Value::accept( jsonArg ) ) return "error: invalid json payload";
				ext::json::decode( payloadJson, jsonArg );
			}
			bool listeners = limen::hook::exists( name );
			pod::Hook::userdata_t payload;
			const auto why = limen::hook::fromJson( name, payloadJson, payload );
			if ( !why.empty() ) return "error: " + name + ": " + why;
			limen::hook::call( name, payload );
			return listeners ? "ok" : "ok (no listeners)";
		});

		limen::console::registerCommand( "watch", "Streams matching hook fires to ALL socket clients as '@ {json}' lines (patterns: exact name or '*' glob, space separated; state is global); no args lists current watches", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string arg = trimmed( arguments );
			if ( arg.empty() ) {
				if ( watchPatterns.empty() ) return "no watches";
				return "watching: " + limen::string::join( watchPatterns, " " );
			}
			size_t added = 0;
			size_t start = 0;
			while ( start <= arg.size() ) {
				size_t space = arg.find( ' ', start );
				limen::stl::string pattern = trimmed( arg.substr( start, space == limen::stl::string::npos ? limen::stl::string::npos : space - start ) );
				if ( !pattern.empty() ) {
					if ( pattern.find( '*' ) == limen::stl::string::npos ) internHookName( pattern );
					watchPatterns.emplace_back( pattern );
					++added;
				}
				if ( space == limen::stl::string::npos ) break;
				start = space + 1;
			}
			return added > 0 ? FMT_FORMAT( "watching {} pattern(s)", added ) : "invalid invocation: watch [pattern ...]";
		});
		limen::console::registerCommand( "unwatch", "Clears all watch patterns (stops event pushes)", [&]( ) -> limen::stl::string {
			size_t had = watchPatterns.size();
			watchPatterns.clear();
			return FMT_FORMAT( "cleared {} watch(es)", had );
		});

		limen::console::registerCommand( "screenshot", "Saves a screenshot to [path] (default: user://screenshots/{timestamp}.png); `screenshot gui [path]` is the GUI's own layer (the menus, imgui), which the scene's is not; `screenshot swapchain [path]` is what was last presented; `screenshot feed [path]` a camera's feed (the first that draws)", [&]( const limen::stl::string& arguments ) -> limen::stl::string {
			limen::stl::string filename = trimmed( arguments );
			const bool guiLayer = filename == "gui" || filename.rfind( "gui ", 0 ) == 0;
			if ( guiLayer ) filename = trimmed( filename.substr( 3 ) );
			const bool presented = filename == "swapchain" || filename.rfind( "swapchain ", 0 ) == 0;
			if ( presented ) filename = trimmed( filename.substr( 9 ) );
			const bool feed = filename == "feed" || filename.rfind( "feed ", 0 ) == 0;
			if ( feed ) filename = trimmed( filename.substr( 4 ) );
			if ( filename.empty() ) {
				std::time_t t = std::time( nullptr );
				filename = "user://screenshots/" + limen::string::time( "%Y-%m-%d_%H-%M-%S", t ) + ".png";
			}
			auto image = limen::renderer::screenshot( presented ? limen::renderer::Capture::SWAPCHAIN : guiLayer ? limen::renderer::Capture::GUI : feed ? limen::renderer::Capture::FEED : limen::renderer::Capture::SCENE );
			if ( image.pixels.empty() ) return "error: nothing capturable is being rendered";
			if ( !limen::image::save( image, filename ) ) return "error: failed to save screenshot: " + filename;
			return "screenshot saved: " + filename;
		});

		session = new Session();
		session->running = true;
		// this could probably be done better (like tied to limen::threads)
		// the stdin channel stays headless-only: headful cin belongs to the terminal
	#if LIMEN_ENV_LINUX
		if ( limen::headless ) std::thread( [](){
			int fd = STDIN_FILENO;
			bool connected = true;
			limen::stl::string partial;
			char chunk[4096];
			while ( session->running.load() ) {
				if ( connected ) {
					pollfd p = { fd, POLLIN, 0 };
					int r = poll( &p, 1, 100 );
					if ( r < 0 ) {
						if ( errno == EINTR ) continue;
						connected = false;
						continue;
					}
					if ( r == 0 ) continue; // timeout: re-check running
					if ( p.revents & POLLIN ) {
						ssize_t n = read( fd, chunk, sizeof(chunk) );
						if ( n > 0 ) {
							partial.append( chunk, static_cast<size_t>(n) );
							size_t nl;
							while ( ( nl = partial.find('\n') ) != limen::stl::string::npos ) {
								limen::stl::string line = partial.substr( 0, nl );
								partial.erase( 0, nl + 1 );
								while ( !line.empty() && ( line.back() == '\r' || line.back() == '\n' ) ) line.pop_back();
								if ( line.empty() ) continue;
								std::lock_guard<std::mutex> lock( session->mutex );
								session->queue.emplace_back( QueuedLine{ 0, line } );
							}
						}
						else if ( n == 0 ) connected = false; // EOF
						else if ( errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK ) connected = false;
					}
					else if ( p.revents & ( POLLHUP | POLLERR | POLLNVAL ) ) connected = false;
				}
				else {
					std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
				}
			}
			if ( !connected ) {
				std::lock_guard<std::mutex> lock( session->mutex );
				session->eof = true;
			}
		}).detach();
	#endif

		limen::io::socket::onLine = []( size_t slot, const limen::stl::string& line ) {
			std::lock_guard<std::mutex> lock( session->mutex );
			session->queue.emplace_back( QueuedLine{ slot + 1, line } );
		};
		limen::io::socket::onDisconnect = []( size_t slot ) {
			++session->commandId;
			limen::io::socket::send( slot, FMT_FORMAT( "#{} {{\"ok\":false,\"output\":\"error: line too long\"}}\n", session->commandId ) );
		};
		bool socketStarted = false;
		if ( limen::socketRequested ) socketStarted = limen::io::socket::start( limen::socketPath );
		if ( socketStarted ) LIMEN_MSG_INFO("Console: command socket listening on {}", limen::io::socket::getPath() );

		// hook-call stream observer
		limen::hook::observe( []( const limen::hook::name_t& name, const pod::Hook::userdata_t& payload ) {
			if ( watchPatterns.empty() ) return;
			auto found = hookNameTexts.find( name );
			if ( found == hookNameTexts.end() ) return;
			for ( auto& pattern : watchPatterns ) if ( limen::string::globbed( found->second, pattern ) ) { pushEvent( found->second, payload ); return; }
		} );
		for ( const char* known : { "window:Resized", "window:Focus.Changed", "window:Mouse.CursorVisibility", "window:Title.Changed" } ) internHookName( known );

		// honest channel list: stdin is headless-only (and POSIX; the reader thread is poll()-based), the socket needs --io-socket
	#if LIMEN_ENV_LINUX
		bool stdinReady = limen::headless;
	#else
		bool stdinReady = false;
	#endif
		// braces on purpose: LIMEN_MSG_INFO expands to a statement that ends in ';' (empty statement kills the else)
		if ( socketStarted && stdinReady ) {
			LIMEN_MSG_INFO("Console: command channels ready (stdin + {}; 'help' for a list)", limen::io::socket::getPath() );
		} else if ( socketStarted ) {
			LIMEN_MSG_INFO("Console: command channel ready ({}; 'help' for a list)", limen::io::socket::getPath() );
		} else if ( stdinReady ) {
			LIMEN_MSG_INFO("Console: command channel ready (send command lines on stdin, 'help' for a list)");
		}
	}
}

void limen::console::initialize() {
#if !LIMEN_ENV_DREAMCAST // (demos are the PC's)
	limen::console::registerCommand("demo", "Records what the player and the bodies do and plays it back, or flies a path through a scene and measures it: demo record|stop|mark|play|bench|status|list (demo with no arguments says how)", [&]( const limen::stl::string& arguments )->limen::stl::string{
		return limen::demo::command( arguments );
	});
#endif
	limen::console::registerCommand("clear", "Clears the console of messages", [&]()->limen::stl::string{
		limen::console::clear();
		return "";
	});
	limen::console::registerCommand("quit", "Quits the game", [&]()->limen::stl::string{
		limen::hook::call("system:Quit");
		return "";
	});
	
	limen::console::registerCommand("help", "Prints a list of commands and a description of what they do", [&]( const limen::stl::string& name )->limen::stl::string{
		if ( name == "" ) {
			limen::stl::vector<limen::stl::string> outputs = {"List of commands:"};
			for ( auto& pair : limen::console::commands ) {
				outputs.emplace_back(pair.first + ": " + pair.second.description);
			}
			return limen::string::join( outputs, "\n");
		}

		if ( limen::console::commands.count( name ) == 0 ) {
			return "Unknown command: " + name;
		}

		return name + ": " + limen::console::commands[name].description;
	});

	limen::console::registerCommand("callHook", "Calls a hook, the JSON object made into what its hooks take through its property table; its results' properties", [&]( const limen::stl::string& arguments )->limen::stl::string{
		if ( arguments.empty() ) return "invalid invocation";

		limen::stl::string hookName;
		limen::stl::string jsonArgs;
		size_t spaceIdx = limen::stl::string::npos;

		// quoted hook names
		if ( arguments[0] == '"' ) {
			size_t endQuote = arguments.find('"', 1);
			if ( endQuote != limen::stl::string::npos ) {
				hookName = arguments.substr(1, endQuote - 1);
				spaceIdx = arguments.find_first_not_of(' ', endQuote + 1);
				if ( spaceIdx != limen::stl::string::npos ) jsonArgs = arguments.substr(spaceIdx);
			}
		} else {
			// unquoted hook names
			spaceIdx = arguments.find(' ');
			if ( spaceIdx != limen::stl::string::npos ) {
				hookName = arguments.substr(0, spaceIdx);
				size_t nextChar = arguments.find_first_not_of(' ', spaceIdx);
				if ( nextChar != limen::stl::string::npos ) jsonArgs = arguments.substr(nextChar);
			} else {
				hookName = arguments;
			}
		}

		ext::json::Value json;
		if ( !jsonArgs.empty() && !ext::json::Value::accept( jsonArgs ) ) return "error: invalid json payload";
		if ( !jsonArgs.empty() ) ext::json::decode( json, jsonArgs );
		pod::Hook::userdata_t payload;
		const auto why = limen::hook::fromJson( hookName, json, payload );
		if ( !why.empty() ) return "error: " + hookName + ": " + why;
		const auto results = limen::hook::call( hookName, payload );

		limen::stl::string s_result = "";
		for ( auto i = 0; i < results.size(); ++i ) {
			ext::json::Value result;
			if ( limen::hook::toJson( results[i], result ) ) s_result += FMT_FORMAT("\n[{}] => {}", i, ext::json::encode( result ));
			else if ( results[i].size() > 0 ) s_result += FMT_FORMAT("\n[{}] => {}", i, limen::hook::nameOf( pod::Hook::Type{ results[i].type(), results[i].size() } ));
		}

		return "Hook executed: " + hookName + s_result;
	});
	
	// the settings (limen::settings): a name is its path in the settings
	auto describeSetting = []( const limen::stl::string& name ) -> limen::stl::string {
		const auto* setting = limen::settings::find( name );
		limen::stl::string text = FMT_FORMAT( "{} = {} (default {})", name, ext::json::encode( limen::settings::get( name ) ), ext::json::encode( limen::settings::fallback( name ) ) );
		if ( !setting ) return text + ", not declared: it takes when it is next read";
		switch ( setting->apply ) {
			case limen::settings::Apply::VIEW: text += ", the view is made again"; break;
			case limen::settings::Apply::RENDERER: text += ", the renderer is made again"; break;
			case limen::settings::Apply::LAUNCH: text += ", at the next launch"; break;
			default: break;
		}
		if ( !ext::json::isNull( setting->values ) ) text += ", " + ext::json::encode( setting->values );
		return text + ( setting->description.empty() ? "" : ": " + setting->description );
	};
	limen::console::registerCommand("set", "A setting: `set <name>` says what it is, `set <name> <value>` sets it and keeps it in user.cfg (user/) (the name is its path in the settings, quoted if it has a space; `settings list` lists the menu's)", [=]( const limen::stl::string& arguments )->limen::stl::string{
		limen::stl::string name; ext::json::Value value;
		if ( !limen::settings::parse( arguments, name, value ) ) {
			if ( name.empty() ) return "invalid invocation: set <name> [value]";
			return describeSetting( name );
		}
		auto why = limen::settings::set( name, value );
		if ( !why.empty() ) return "error: " + why;
		return describeSetting( name );
	});
	// the binds (configs/input.json's input.binds and input.sets, the user's in user.cfg): a key's or a controller's button's command line (a pad's in the binding set in use)
	limen::console::registerCommand("bind", "A key's (or a controller button's: pad.south, right_hand.a) command line: `bind` (all), `bind <key>`, `bind <key> <command>` (kept in configs/user.cfg; `;` between commands; a pad's in the binding set in use, input.sets.<set>); one that starts with + is an action, held while the key is (+forward, +jump, +use: configs/input.json)", [=]( const limen::stl::string& arguments )->limen::stl::string{
		const auto line = limen::string::trim( arguments );
		if ( line.empty() ) {
			limen::stl::vector<limen::stl::string> lines;
			for ( const auto& [ key, command ] : limen::inputs::binds() ) if ( !command.empty() ) lines.emplace_back( key + " " + command );
			std::sort( lines.begin(), lines.end() );
			limen::stl::string text = "binding set: " + limen::inputs::set() + "\n";
			for ( auto& l : lines ) text += l + "\n";
			return text;
		}
		const size_t space = line.find_first_of( " \t" );
		limen::stl::string key;
		if ( !limen::inputs::bindable( line.substr( 0, space ), &key ) ) return "error: no key or button is named " + line.substr( 0, space );
		if ( space == limen::stl::string::npos ) return key + " " + limen::settings::get( limen::inputs::setting( key ) ).as<limen::stl::string>( "" );
		limen::stl::string command = limen::string::trim( line.substr( space ) );
		if ( command.size() >= 2 && command.front() == '"' && command.back() == '"' ) command = command.substr( 1, command.size() - 2 );
		ext::json::Value value; value = command;
		auto why = limen::settings::set( limen::inputs::setting( key ), value );
		return why.empty() ? key + " " + command : "error: " + why;
	});
	limen::console::registerCommand("unbind", "A key's (or a controller button's) bind taken off: `unbind <key>` (kept in configs/user.cfg)", [=]( const limen::stl::string& arguments )->limen::stl::string{
		limen::stl::string key;
		if ( !limen::inputs::bindable( limen::string::trim( arguments ), &key ) ) return "error: no key or button is named " + limen::string::trim( arguments );
		ext::json::Value none; none = limen::stl::string();
		auto why = limen::settings::set( limen::inputs::setting( key ), none );
		return why.empty() ? key + " unbound" : "error: " + why;
	});
	limen::console::registerCommand("reset", "A setting back to its default, out of configs/user.cfg: `reset <name>`", [=]( const limen::stl::string& arguments )->limen::stl::string{
		limen::stl::string name = limen::string::trim( arguments );
		if ( name.size() >= 2 && name.front() == '"' && name.back() == '"' ) name = name.substr( 1, name.size() - 2 );
		if ( name.empty() ) return "invalid invocation: reset <name>";
		limen::settings::reset( name );
		return describeSetting( name );
	});
	limen::console::registerCommand("settings", "The settings menu; `settings list [text]`: the settings it has (whose name has the text), * the user's", [=]( const limen::stl::string& arguments )->limen::stl::string{
		limen::stl::string filter = limen::string::trim( arguments ), text;
		if ( filter.empty() ) {
			pod::payloads::menuOpen payload;
			payload.name = "settings";
			limen::hook::call( "menu:Open", payload );
			return "settings menu";
		}
		if ( filter != "list" && !filter.starts_with( "list " ) ) return "invalid invocation: settings [list [text]]";
		filter = limen::string::trim( filter.substr( 4 ) );
		for ( auto* setting : limen::settings::declared() ) {
			if ( !filter.empty() && setting->name.find( filter ) == limen::stl::string::npos ) continue;
			text += ( limen::settings::changed( setting->name ) ? "* " : "  " ) + describeSetting( setting->name ) + "\n";
		}
		return text.empty() ? "none" : text;
	});

	limen::console::registerCommand("json", "Modifies the gamestate by setting a JSON value", [&]( const limen::stl::string& arguments )->limen::stl::string{
		size_t eqPos = arguments.find('=');

		// query
		if ( eqPos == limen::stl::string::npos ) {
			ext::json::Value target = limen::config;
			limen::stl::string query = arguments;
			query.erase(query.find_last_not_of(" \t") + 1);

			return ext::json::encode( query == "" ? target : ext::json::path( target, query ), {
				.pretty = true
			} );
		}

		// set mode
		limen::stl::string keyString = arguments.substr(0, eqPos);
		keyString.erase(keyString.find_last_not_of(" \t") + 1);

		limen::stl::string valueString = arguments.substr(eqPos + 1);
		valueString.erase(0, valueString.find_first_not_of(" \t"));

		ext::json::Value value;
		ext::json::decode( value, valueString );

		ext::json::path( limen::config, keyString ) = value;
		limen::load( limen::config );
		limen::settings::refresh(); // (the blocks: what it changed of them told)

		return "Value `" + keyString + "` set to `" + ext::json::encode( value ) + "`";
	});

	limen::console::registerCommand("scene", "Prints the scene graph", [&]( const limen::stl::string& arguments )->limen::stl::string{
		limen::stl::string res;

		std::function<void(limen::Entity*, int)> filter = [&]( limen::Entity* entity, int indent ) {
			for ( int i = 0; i < indent; ++i ) res += "\t";
			res += limen::string::toString(entity->as<limen::Object>()) + " ";
			if ( entity->hasComponent<pod::Transform<>>() ) {
				pod::Transform<> t = limen::transform::flatten(entity->getComponent<pod::Transform<>>());
				res += limen::string::toString(t.position) + " " + limen::string::toString(t.orientation);
			}
			res += "\n";
		};
		for ( limen::Scene* scene : limen::scene::scenes ) {
			if ( !scene ) continue;
			res += FMT_FORMAT("Scene: {}: {}\n", scene->name(), scene->uid());
			scene->process(filter, 1);
		}

		return res;
	});

	limen::console::registerCommand("entity", "An entity's properties: all of them, one (`entity <uid> light.power`), or one set (`entity <uid> light.power = 6`)", [&]( const limen::stl::string& arguments )->limen::stl::string{
		size_t firstSpace = arguments.find(' ');
		limen::stl::string IDstring = arguments.substr(0, firstSpace);
		if ( IDstring.empty() ) return "invalid invocation";

		size_t ID = std::stoi( IDstring );
		limen::Object* entity = (limen::Object*) limen::Entity::globalFindByUid( ID );
		if ( !entity ) return "entity not found: " + IDstring;

		// what its tables hold, at their paths
		const auto all = [&]{
			ext::json::Value out;
			for ( const auto& bound : limen::property::of( *entity ) ) limen::property::save( *bound.binding->table, bound.object, out, true );
			return out;
		};
		if ( firstSpace == limen::stl::string::npos ) return ext::json::encode( all(), { .pretty = true } );

		limen::stl::string remainder = arguments.substr(firstSpace + 1);
		remainder.erase(0, remainder.find_first_not_of(" \t"));
		size_t eqPos = remainder.find('=');

		// query mode
		if ( eqPos == limen::stl::string::npos ) {
			remainder.erase(remainder.find_last_not_of(" \t") + 1);
			if ( remainder.empty() ) return ext::json::encode( all(), { .pretty = true } );
			if ( limen::property::find( *entity, remainder ).binding ) return ext::json::encode( limen::property::get( *entity, remainder ), { .pretty = true } );
			ext::json::Value target = all();
			return ext::json::encode( ext::json::path( target, remainder ), { .pretty = true } );
		}

		// set mode
		limen::stl::string keyString = remainder.substr(0, eqPos);
		keyString.erase(keyString.find_last_not_of(" \t") + 1);
		limen::stl::string valueString = remainder.substr(eqPos + 1);
		valueString.erase(0, valueString.find_first_not_of(" \t"));

		ext::json::Value value;
		ext::json::decode( value, valueString );
		const auto why = limen::property::set( *entity, keyString, value );
		if ( !why.empty() ) return why;
		return "Value `" + keyString + "` set to `" + ext::json::encode( value ) + "`";
	});


	// agentic I/O is independent of the render mode: --io-socket works on a headful game too, lucid's link on a Dreamcast
	if ( limen::headless || limen::socketRequested || ext::lucid::linked ) initializeAgenticCommands();
}

void limen::console::pump() {
	if ( !session ) return;
	limen::io::socket::poll(); // no-op when no socket was requested; queues socket lines into the session
	for ( limen::stl::string line; ext::lucid::read( line ); ) {
		std::lock_guard<std::mutex> lock( session->mutex );
		session->queue.emplace_back( QueuedLine{ LUCID_TRANSPORT, line } );
	}

	limen::stl::vector<QueuedLine> lines;
	bool announceEOF = false;
	{
		std::lock_guard<std::mutex> lock( session->mutex );
		lines.swap( session->queue );
		if ( session->eof && !session->eofAnnounced ) {
			session->eofAnnounced = true;
			announceEOF = true;
		}
	}
	for ( auto& line : lines ) dispatchLine( line );
	if ( announceEOF ) {
		session->running = false;
		LIMEN_MSG_INFO("Headless: stdin closed; stdin command channel disabled ('quit' or SIGTERM stops the engine)");
	}
}

void limen::console::terminate() {
	if ( session ) session->running = false;
	limen::io::socket::stop();
}

std::mutex& limen::console::logMutex() { static std::mutex mutex; return mutex; }
void limen::console::clear() {
	std::lock_guard<std::mutex> lock( limen::console::logMutex() );
	limen::console::log.clear();
}
void limen::console::print( const limen::stl::string& str ) {
	std::lock_guard<std::mutex> lock( limen::console::logMutex() );
	limen::console::log.emplace_back( str );
}
limen::stl::string limen::console::execute( const limen::stl::string& input ) {
	limen::console::history.emplace_back( input );
	limen::console::print("> " + input);

	limen::stl::string output;

	size_t firstChar = input.find_first_not_of(" \t");

	if ( firstChar != limen::stl::string::npos ) {
		size_t spacePos = input.find(' ', firstChar);

		limen::stl::string command;
		limen::stl::string arguments = "";

		if ( spacePos != limen::stl::string::npos ) {
			command = input.substr(firstChar, spacePos - firstChar);

			size_t argStart = input.find_first_not_of(" \t", spacePos);
			if ( argStart != limen::stl::string::npos ) {
				arguments = input.substr(argStart);
			}
		} else {
			command = input.substr(firstChar);
		}

		output = limen::console::execute( command, arguments );
	} else {
		output = "Unknown command: " + input;
	}

	limen::console::print("< " + output);

	return output;
}
limen::stl::string limen::console::execute( const limen::stl::string& command, const limen::stl::string& arguments ) {
	if ( limen::console::commands.count( command ) == 0 ) return "Unknown command: " + command;
	return limen::console::commands[command].callback( arguments );
}

// callback( ["arg1", "arg2"] )
void limen::console::registerCommand( const limen::stl::string& name, const limen::stl::string& description, const std::function<limen::stl::string(const limen::stl::vector<limen::stl::string>&)>& callback ) {
	if ( limen::console::commands.count( name ) > 0 ) {
		LIMEN_MSG_ERROR("Command already registered: {}", name);
		return;
	}
	limen::console::commands[name] = {
		.description = description,
		.callback = [callback](const limen::stl::string& arguments)->limen::stl::string{
			return callback( limen::string::split( arguments, " " ) );
		},
	};
}
// callback( "arg1 arg2" )
void limen::console::registerCommand( const limen::stl::string& name, const limen::stl::string& description, const std::function<limen::stl::string(const limen::stl::string&)>& callback ) {
	if ( limen::console::commands.count( name ) > 0 ) {
		LIMEN_MSG_ERROR("Command already registered: {}", name);
		return;
	}
	limen::console::commands[name] = {
		.description = description,
		.callback = callback,
	};
}
// callback()
void limen::console::registerCommand( const limen::stl::string& name, const limen::stl::string& description, const std::function<limen::stl::string()>& callback ) {
	if ( limen::console::commands.count( name ) > 0 ) {
		LIMEN_MSG_ERROR("Command already registered: {}", name);
		return;
	}
	limen::console::commands[name] = {
		.description = description,
		.callback = [callback](const limen::stl::string&)->limen::stl::string{
			return callback();
		},
	};
}
bool limen::console::unregisterCommand( const limen::stl::string& name ) {
	return limen::console::commands.erase( name ) > 0;
}
