#include <uf/utils/debug/profile.h>
#include <uf/ext/lua/lua.h>

#if UF_USE_LUA

bool ext::lua::enabled = true;
sol::state ext::lua::state;
uf::stl::string ext::lua::main;
uf::stl::unordered_map<uf::stl::string, uf::stl::string> ext::lua::modules;

#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/icon.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/utils/string/io.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/window/window.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/game/game.h>
#include <uf/engine/save/save.h>
#include <uf/ext/lua/io.h>
#include <uf/ext/lua/hook.h>
#include <uf/ext/lua/properties.h>
#include <algorithm>
#include <cmath>

namespace {
	struct vfs_reader {
		uf::stl::vector<uint8_t> buffer;
		bool read_once;

		vfs_reader(const uf::stl::string& filename) : read_once(false) {
			uf::io::readAsBuffer(buffer, filename);
		}

		static const char* read(lua_State*, void* data, size_t* size) {
			vfs_reader* reader = static_cast<vfs_reader*>(data);

			if (!reader->read_once && !reader->buffer.empty()) {
				*size = reader->buffer.size();
				reader->read_once = true;
				return reinterpret_cast<const char*>(reader->buffer.data());
			}

			*size = 0;
			return nullptr;
		}
	};

	ext::json::Value encodeNode( sol::object obj ) {
		if ( obj.get_type() == sol::type::boolean ) return ext::json::Value(obj.as<bool>());
		if ( obj.get_type() == sol::type::number ) return ext::json::Value(obj.as<double>());
		if ( obj.get_type() == sol::type::string ) return ext::json::Value(obj.as<uf::stl::string>());

		if ( obj.get_type() == sol::type::table ) {
			sol::table t = obj.as<sol::table>();
			ext::json::Value json;

			bool isArray = true;
			size_t expectedIndex = 1;
			for (auto& kv : t) {
				if (kv.first.get_type() != sol::type::number || kv.first.as<size_t>() != expectedIndex++) {
					isArray = false;
					break;
				}
			}

			if ( isArray ) {
				for ( auto& kv : t ) json.emplace_back( encodeNode(kv.second) );
			} else {
				for ( auto& kv : t ) {
					if ( kv.first.get_type() == sol::type::string ) {
						json[kv.first.as<uf::stl::string>()] = encodeNode( kv.second );
					}
				}
			}
			return json;
		}
		return ext::json::Value();
	}

	sol::object decodeNode(const ext::json::Value& json) {
		if ( json.is_null() ) return sol::lua_nil;
		if ( json.is_boolean() ) return sol::make_object(ext::lua::state, json.as<bool>());
		if ( json.is_number() ) return sol::make_object(ext::lua::state, json.as<double>());
		if ( json.is_string() ) return sol::make_object(ext::lua::state, json.as<uf::stl::string>());

		if ( json.is_array() ) {
			sol::table t = ext::lua::state.create_table();
			ext::json::forEach(json, [&](size_t i, const ext::json::Value& val) {
				t[i + 1] = decodeNode(val);
			});
			return t;
		}

		if ( json.is_object() ) {
			sol::table t = ext::lua::state.create_table();
			ext::json::forEach(json, [&](const uf::stl::string& key, const ext::json::Value& val) {
				t[key] = decodeNode(val);
			});
			return t;
		}
		return sol::lua_nil;
	}
}

sol::table ext::lua::createTable() {
	return sol::table(ext::lua::state, sol::create);
}
uf::stl::string ext::lua::sanitize( const uf::stl::string& dirty, int index  ) {
	auto split = uf::string::split( dirty, "::" );
	if ( index < 0 ) index = split.size() + index;
	uf::stl::string part = split.at(index);
	part = uf::string::replace( part, "<>", "" );
	return part;
}

/*
std::optional<uf::stl::string> ext::lua::encode( sol::table table ) {
	LUA_FUN fun = ext::lua::state["json"]["encode"];
	auto result = fun( table );
#if UF_LUA_PCALLS
	if ( !result.valid() ) {
		sol::error err = result;
		UF_MSG_ERROR("{}", err.what())
		return "{}";
	}
#endif
	return result;
}
std::optional<sol::table> ext::lua::decode( const uf::stl::string& string ) {
	LUA_FUN fun = ext::lua::state["json"]["decode"];
	auto result = fun( string );
#if UF_LUA_PCALLS
	if ( !result.valid() ) {
		sol::error err = result;
		UF_MSG_ERROR("{}", err.what())
		return createTable();
	}
#endif
	return result;
}
*/

uf::stl::string ext::json::encode( const sol::table& table ) {
	return ext::lua::state["json"]["encode"]( table );
}
uf::Serializer ext::lua::toSerializer( const sol::table& table ) {
	uf::Serializer serializer;
	serializer.deserialize( ext::json::encode( table ) );
	return serializer;
}

std::optional<ext::json::Value> ext::lua::encode(sol::table table) {
	return ::encodeNode(table);
}
std::optional<sol::table> ext::lua::decode(const ext::json::Value& json) {
	sol::object obj = ::decodeNode(json);
	if ( obj.is<sol::table>() ) return obj.as<sol::table>();
	return ext::lua::state.create_table();
}
sol::object ext::lua::fromJson( const ext::json::Value& json ) { return ::decodeNode( json ); }
ext::json::Value ext::lua::toJson( const sol::object& object ) { return ::encodeNode( object ); }

uf::stl::vector<std::function<void()>>* ext::lua::onInitializationFunctions = NULL;
void ext::lua::onInitialization( const std::function<void()>& function ) {
	if ( !ext::lua::onInitializationFunctions ) {
		ext::lua::onInitializationFunctions = new uf::stl::vector<std::function<void()>>;
	}
	auto& functions = *ext::lua::onInitializationFunctions;
	functions.emplace_back(function);
}


namespace binds {
	// hooks of any payload, see ext/lua/hook.h
	namespace hook {
		// its id
		size_t add( const uf::stl::string& name, LUA_FUN function ) {
			return uf::hooks.addHook( name, ext::lua::handler( function ), pod::Hook::Type{ .any = true } );
		}
		// the first result a script can take, nil if none
		sol::object call( const uf::stl::string& name, sol::object payload ) {
			pod::Hook::userdata_t made;
			if ( !ext::lua::payload( name, payload, made ) ) return sol::lua_nil;
			return ext::lua::result( uf::hooks.call( name, made ) );
		}
	}
	namespace entities {
		uf::Object* get( const uint& uid ) { auto* found = uf::Entity::globalFindByUid( uid ); return found ? &found->as<uf::Object>() : NULL; } // nil when there is none
		uf::Object& create( sol::optional<bool> init ) {
			auto& entity = uf::instantiator::instantiate("Object");
			if ( init.value_or(true) ) entity.initialize();
			return entity;
		};
		uf::Object& currentScene() {
			return uf::scene::getCurrentScene().as<uf::Object>();
		};
		uf::Object& controller(){
			return uf::scene::getCurrentScene().getPlayer().as<uf::Object>();
		};
		void destroy( uf::Object& object ) {
			object.queueDeletion();
		//	object.as<uf::Entity>().destroy();
		//	object.destroy();
		//	delete &object;
		};
		uf::stl::vector<uf::Entity*> all() {
			return uf::scene::getCurrentScene().getGraph().get();
		}
	}
	namespace string {
		uf::stl::string extension( const uf::stl::string& filename ) {
			return uf::io::extension( filename );
		};
		uf::stl::string resolveURI( const uf::stl::string& filename, sol::variadic_args va ) {
			auto it = va.begin();
			uf::stl::string root = it != va.end() ? *(it++) : uf::stl::string("");
			return uf::io::resolveURI( filename, root );
		};
		uf::stl::string si( sol::variadic_args va ) {
			auto it = va.begin();
			double value = *(it++);
			uf::stl::string unit = *(it++);
			size_t precision = va.size() > 2 ? *(it++) : 3;
			return uf::string::si( value, unit, precision );
		};
	}
	namespace lightmaps {
		void setLevel( int32_t id, float level ) { uf::graph::setLightLevel( id, level ); }
		float getLevel( int32_t id ) { return uf::graph::lightLevel( id ); }
	}
	namespace ambient {
		sol::table at( const pod::Vector3f& position ) {
			auto result = ext::lua::createTable();
			const auto& probes = uf::graph::ofCurrentScene<pod::AmbientProbes>();
			pod::Vector3f cube[6];
			if ( !probes.sample( position, cube ) ) return result;
			for ( size_t i = 0; i < 6; ++i ) {
				auto color = ext::lua::createTable();
				color[1] = cube[i].x; color[2] = cube[i].y; color[3] = cube[i].z;
				result[i + 1] = color;
			}
			return result;
		}
	}
	namespace io {
		void print( sol::variadic_args va ) {
			size_t count = va.size();
			for ( auto value : va ) {
				uf::stl::string str = ext::lua::state["tostring"]( value );
				::fmt::print("{}", str);
				if ( --count != 0 ) ::fmt::print("\t");
			}
			::fmt::print("\n");
			fflush(stdout);
		};
		// a file by its vfs name, `valve://scripts/...` and mounted archives too; "" if none
		uf::stl::string read( const uf::stl::string& uri ) {
			uf::stl::string contents;
			if ( !uf::io::readAsString( contents, uri ) ) return "";
			return contents;
		};
		bool exists( const uf::stl::string& uri ) {
			return uf::vfs::exists( uri );
		};
		// files of an extension under a vfs folder like `valve://models/`, recursive, unique and sorted
		// a model's cached icon, rendered on the async thread on request, two at a time so ask again: its file, "" until then, and whether it failed
		std::tuple<uf::stl::string, bool> icon( const uf::stl::string& model, sol::optional<uint32_t> size ) {
			bool failed = false;
			auto file = uf::graph::icon( model, size.value_or( 128 ), &failed );
			return { file, failed };
		};
		sol::table list( const uf::stl::string& uri, sol::optional<uf::stl::string> extension, sol::optional<bool> recursive ) {
			auto files = uf::vfs::list( uri, extension.value_or( "" ), recursive.value_or( false ) );
			std::sort( files.begin(), files.end() );
			files.erase( std::unique( files.begin(), files.end() ), files.end() );
			sol::table table = ext::lua::createTable();
			for ( const auto& file : files ) table.add( file );
			return table;
		};
	}
	namespace math {
		double clamp( double value, double min, double max ) {
			return std::clamp( value, min, max );
		};
	}
	namespace time {
		double current(){ return uf::physics::time::current; };
		double previous(){ return uf::physics::time::previous; };
		double delta(){ return uf::physics::time::delta; };
		double clock(){ return uf::profile::now() * 1.0e-9; } // steady seconds, for timing script work
	}
	namespace physics {
		pod::PhysicsBody& create( uf::Object& object, sol::optional<float> mass, sol::optional<pod::Vector3f> center ) {
			return uf::physics::create( object, mass.value_or(0.0f), center.value_or(pod::Vector3f{}) );
		}
	}
	namespace json {
		uf::stl::string pretty( const uf::stl::string& json ){
			uf::Serializer serializer = json;
			return serializer.serialize();
		};
		sol::table readFromFile( const uf::stl::string& filename ){
			uf::Serializer serializer;
			serializer.readFromFile( filename );
			auto decoded = ext::lua::decode( serializer );
			return decoded ? decoded.value() : ext::lua::createTable();
		};
		bool writeToFile( sol::table table, const uf::stl::string& path ) {
			if ( uf::io::extension(path) != "json" ) return false;
			auto encoded = ext::lua::encode( table );
			if ( encoded ) {
				uf::Serializer json = encoded.value();
				json.writeToFile( path );
				return true;
			}
			return false;
		};
	}
	namespace inputs {
		bool action( const uf::stl::string& name ) { return uf::inputs::action( name ); }
		// { [key] = its command line }: the keys' and hands' binds and the pad's of the set in use (pad.south)
		sol::table binds() {
			sol::table table = ext::lua::createTable();
			for ( const auto& [ key, line ] : uf::inputs::binds() ) table[key] = line;
			return table;
		}
		void listen( bool on ) {
			static const char owner = 0;
			if ( on ) uf::inputs::focus( &owner, true ); else uf::inputs::release( &owner );
		}
	}
	// uf::settings for the menu: values got and set by name
	namespace settings {
		// Lua numbers are all doubles: write whole ones as integers, msaa 4 not 4.0
		void whole( ext::json::base_value& value ) {
			if ( value.is_number_float() ) { const double d = value.get<double>(); if ( d == std::floor( d ) && std::fabs( d ) < 9.0e15 ) value = (int64_t) d; }
			else if ( value.is_structured() ) for ( auto& child : value ) whole( child );
		}
		sol::table declared() {
			static const char* applies[] = { "live", "view", "renderer", "launch" };
			sol::table list = ext::lua::createTable();
			for ( const auto* setting : uf::settings::declared() ) {
				sol::table entry = ext::lua::createTable();
				entry["name"] = setting->name;
				entry["description"] = setting->description;
				entry["apply"] = applies[(int) setting->apply];
				entry["values"] = ::decodeNode( setting->values );
				entry["backend"] = setting->backend;
				list.add( entry );
			}
			return list;
		}
		sol::object get( const uf::stl::string& name ) { return ::decodeNode( uf::settings::get( name ) ); }
		sol::object fallback( const uf::stl::string& name ) { return ::decodeNode( uf::settings::fallback( name ) ); }
		uf::stl::string set( const uf::stl::string& name, sol::object value ) {
			ext::json::Value json = ::encodeNode( value );
			whole( json );
			return uf::settings::set( name, json );
		}
		void reset( const uf::stl::string& name ) { uf::settings::reset( name ); }
		bool changed( const uf::stl::string& name ) { return uf::settings::changed( name ); }
	}
	// a list of described structs as plain tables, by their property table
	template<typename T> sol::table described( const uf::stl::vector<T>& list ) {
		lua_State* L = ext::lua::state.lua_state();
		lua_createtable( L, (int) list.size(), 0 );
		for ( size_t i = 0; i < list.size(); ++i ) {
			ext::lua::pushDescribed( L, T::properties(), &list[i] );
			lua_rawseti( L, -2, (int) i + 1 );
		}
		return sol::stack::pop<sol::table>( L );
	}
	// uf::game: what New Game lists, each { name, icon, scene, map, of }
	namespace game {
		sol::table list() { return described( uf::game::list() ); }
	}
	// uf::save: saved games; write's report { save = { file, name, scene, map, icon, time, date }, why, records, spawned, unsaid, reasons }, load's why
	// ("": loading)
	namespace save {
		sol::table write( sol::optional<uf::stl::string> name ) {
			const auto report = uf::save::write( name.value_or( "" ) );
			lua_State* L = ext::lua::state.lua_state();
			ext::lua::pushDescribed( L, pod::SaveReport::properties(), &report );
			return sol::stack::pop<sol::table>( L );
		}
		uf::stl::string load( const uf::stl::string& file ) { return uf::save::load( file ); }
		sol::table list() { return described( uf::save::list() ); }
		uf::stl::string status() { return uf::save::status(); }
	}
	namespace os {
		uf::stl::string arch() {
			return UF_ENV;
		}
	}
}

namespace {
	std::mutex mutex;
}

void ext::lua::initialize() {
	if ( !ext::lua::enabled ) return;

	state.open_libraries(
		 sol::lib::base
		,sol::lib::package
		,sol::lib::table
		,sol::lib::math
		,sol::lib::string
		,sol::lib::bit32
#if UF_USE_LUAJIT
		,sol::lib::ffi
		,sol::lib::jit
#endif
	);

	// load modules
	for ( auto pair : modules ) {
		const uf::stl::string& name = pair.first;
		const uf::stl::string& script = pair.second;
		if ( uf::io::extension(script) == "lua" ) {
			uf::stl::string code;
			if ( uf::io::readAsString(code, script) ) {
				// Pass 'script' as the chunk name so your modules also have proper error tracing!
				state.require_script(name, code, true, script);
			} else {
				UF_MSG_ERROR("Lua: failed to load module via VFS: {}", script);
			}
		} else {
			state.require_script(name, script, true);
		}
	}

	// load on-initialization defines
	if ( ext::lua::onInitializationFunctions ) {
		auto& functions = *ext::lua::onInitializationFunctions;
		for ( auto& function : functions ) function();
	}
	
	// `hooks` table
	{

		auto hooks = state["hooks"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::hook::add>( hooks, "add" );
		ext::lua::native::set<&::binds::hook::call>( hooks, "call" );
	}
	// `entities` table
	{
		auto entities = state["entities"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::entities::get>( entities, "get" );
		ext::lua::native::set<&::binds::entities::create>( entities, "create" );
		ext::lua::native::set<&::binds::entities::currentScene>( entities, "currentScene" );
		ext::lua::native::set<&::binds::entities::controller>( entities, "controller" );
		ext::lua::native::set<&::binds::entities::destroy>( entities, "destroy" );
		ext::lua::native::set<&::binds::entities::all>( entities, "all" );
		// by name, class and place; by persistent id, uf::io
		entities.push();
		lua_pushcfunction( state.lua_state(), &ext::lua::io::find ); lua_setfield( state.lua_state(), -2, "find" );
		lua_pushcfunction( state.lua_state(), &ext::lua::io::byId ); lua_setfield( state.lua_state(), -2, "byId" );
		lua_pop( state.lua_state(), 1 );
	}
	// `string` table
	{
		auto string = state["string"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::string::extension>( string, "extension" );
		ext::lua::native::set<&::binds::string::resolveURI>( string, "resolveURI" );
		ext::lua::native::set<&::binds::string::si>( string, "si" );
		
	//	ext::lua::native::set<&uf::string::match>( string, "match" );
		ext::lua::native::set<&uf::string::matched>( string, "matched" );
	}
	// `lightmaps` table: brightness of a map's switchable lightmap lights, Source light styles or Dark animated lights by object number; 1 as baked, 0 off
	{
		auto lightmaps = state["lightmaps"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::lightmaps::setLevel>( lightmaps, "setLevel" );
		ext::lua::native::set<&::binds::lightmaps::getLevel>( lightmaps, "getLevel" );
	}
	// `ambient` table
	{
		auto ambient = state["ambient"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::ambient::at>( ambient, "at" );
	}
	// `io` table
	{
		auto io = state["io"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::io::print>( io, "print" );
		ext::lua::native::set<&::binds::io::read>( io, "read" );
		ext::lua::native::set<&::binds::io::exists>( io, "exists" );
		ext::lua::native::set<&::binds::io::list>( io, "list" );
		ext::lua::native::set<&::binds::io::icon>( io, "icon" );
	}
	// `math` table
	{
		auto math = state["math"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::math::clamp>( math, "clamp" );
	}
	// `time` table
	{
		auto time = state["time"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::time::current>( time, "current" );
		ext::lua::native::set<&::binds::time::previous>( time, "previous" );
		ext::lua::native::set<&::binds::time::delta>( time, "delta" );
		ext::lua::native::set<&::binds::time::clock>( time, "clock" );
	}
	// `physics` table
	{
		auto physics = state["physics"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::physics::create>( physics, "create" );
	}
	// `json` table
	{
		auto json = state["json"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::json::pretty>( json, "pretty" );
		ext::lua::native::set<&::binds::json::readFromFile>( json, "readFromFile" );
		ext::lua::native::set<&::binds::json::writeToFile>( json, "writeToFile" );
	}
	// `window` table
	{
		auto window = state["window"].get_or_create<sol::table>();
		ext::lua::native::set<&uf::Window::isKeyPressed>( window, "keyPressed" );
	}
	// the binds: an action held, the key pressed this frame, and keys captured from other readers, as a menu waiting to bind a key does;
	// what is bound, the setting a bind is kept under, what a key or button is called (pad.south: "A"), the pads' binding set in use
	{
		auto inputs = state["inputs"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::inputs::action>( inputs, "action" );
		ext::lua::native::set<&uf::inputs::pressed>( inputs, "pressed" );
		ext::lua::native::set<&::binds::inputs::listen>( inputs, "listen" );
		ext::lua::native::set<&::binds::inputs::binds>( inputs, "binds" );
		ext::lua::native::set<&uf::inputs::setting>( inputs, "setting" );
		ext::lua::native::set<&uf::inputs::label>( inputs, "label" );
		ext::lua::native::set<&uf::inputs::set>( inputs, "set" );
	}
	// `settings` table
	{
		auto settings = state["settings"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::settings::declared>( settings, "declared" );
		ext::lua::native::set<&::binds::settings::get>( settings, "get" );
		ext::lua::native::set<&::binds::settings::fallback>( settings, "fallback" );
		ext::lua::native::set<&::binds::settings::set>( settings, "set" );
		ext::lua::native::set<&::binds::settings::reset>( settings, "reset" );
		ext::lua::native::set<&::binds::settings::changed>( settings, "changed" );
	}
	// `game` table
	{
		auto game = state["game"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::game::list>( game, "list" );
	}
	// `save` table
	{
		auto save = state["save"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::save::write>( save, "write" );
		ext::lua::native::set<&::binds::save::load>( save, "load" );
		ext::lua::native::set<&::binds::save::list>( save, "list" );
		ext::lua::native::set<&::binds::save::status>( save, "status" );
	}
	// `os` table
	{
		auto os = state["os"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::os::arch>( os, "arch" );
	}
	// `inputs` table
	{
		auto inputs = state["inputs"].get_or_create<sol::table>();
		ext::lua::native::set<&uf::inputs::key>( inputs, "key" );
		ext::lua::native::set<&uf::inputs::analog>( inputs, "analog" );
		ext::lua::native::set<&uf::inputs::analog2>( inputs, "analog2" );
	}
	run(main);
}
bool ext::lua::run( const uf::stl::string& s, bool safe ) {
	// is file
	if ( uf::io::extension(s) == "lua" ) {
		uf::stl::string resolved = uf::io::resolveURI(s);
		vfs_reader reader(resolved);

		uf::stl::string chunkname = "@" + resolved;
		sol::load_result loaded = state.load(vfs_reader::read, &reader, chunkname.c_str());

		if ( !loaded.valid() ) {
			sol::error err = loaded;
			UF_MSG_ERROR("{}", err.what());
			return false;
		}

		if ( safe ) {
			sol::protected_function script = loaded;
			auto result = script();
			if ( !result.valid() ) {
				sol::error err = result;
				UF_MSG_ERROR("{}", err.what());
				return false;
			}
		} else {
			sol::unsafe_function script = loaded;
			script();
		}
	// is string with lua
	} else {
		if ( safe ) {
			auto result = state.safe_script( s, sol::script_pass_on_error );
			if ( !result.valid() ) {
				sol::error err = result;
				UF_MSG_ERROR("{}", err.what());
				return false;
			}
		} else {
			state.script( s );
		}
	}
	return true;
}

pod::LuaScript ext::lua::script( const uf::stl::string& filename ) {
	pod::LuaScript script;
	ext::lua::script( filename, script );
	return script;
}
void ext::lua::script( const uf::stl::string& filename, pod::LuaScript& script ) {
	if ( !ext::lua::enabled ) return;
	std::lock_guard<std::mutex> lock(::mutex);
	script.file = filename;
	script.env = sol::environment( ext::lua::state, sol::create, ext::lua::state.globals() );
}
bool ext::lua::run( const pod::LuaScript& s, bool safe ) {
	// is file
	if ( uf::io::extension(s.file) == "lua" ) {
		uf::stl::string resolved = uf::io::resolveURI(s.file);
		vfs_reader reader(resolved);

		uf::stl::string chunkname = "@" + resolved;
		sol::load_result loaded = state.load(vfs_reader::read, &reader, chunkname.c_str());

		if ( !loaded.valid() ) {
			sol::error err = loaded;
			UF_MSG_ERROR("{}", err.what());
			return false;
		}

		sol::protected_function script = loaded;

		s.env.set_on(script);

		if ( safe ) {
			auto result = script();
			if ( !result.valid() ) {
				sol::error err = result;
				UF_MSG_ERROR("{}", err.what());
				return false;
			}
		} else {
			sol::unsafe_function unsafe_script = script;
			unsafe_script();
		}
	// is string with lua
	} else {
		if ( safe ) {
			auto result = state.safe_script( s.file, s.env, sol::script_pass_on_error );
			if ( !result.valid() ) {
				sol::error err = result;
				UF_MSG_ERROR("{}", err.what());
				return false;
			}
		} else {
			state.script( s.file, s.env );
		}
	}
	return true;
}
void ext::lua::terminate() {
	if ( ext::lua::onInitializationFunctions ) {
		delete ext::lua::onInitializationFunctions;
		ext::lua::onInitializationFunctions = NULL;
	}
}
#endif