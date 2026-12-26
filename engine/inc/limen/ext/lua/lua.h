#pragma once

#include <limen/config.h>
#if LIMEN_USE_LUA

#if LIMEN_USE_LUAJIT
	#define SOL_LUAJIT 1
#endif

// only where C++ exceptions are off: LuaJIT raises a Lua error as a C++ exception, and with this Sol's trampolines are
// noexcept, so any error in a Sol-bound call (under pcall too) was std::terminate on the PC (the Dreamcast's Lua longjmps)
#if !defined(__cpp_exceptions) || LIMEN_ENV_DREAMCAST
	#define SOL_NO_EXCEPTIONS 1
#endif

#if !LIMEN_ENV_DREAMCAST
	#define SOL_ALL_SAFETIES_ON 1
#endif
// a callback's error is logged and the program goes on: called protected (lua_pcall) everywhere, the Dreamcast's too, whose Lua longjmps (it
// was unprotected there for the call's cost, c9448f9b, and a script's error was the end of it); 0 calls them unprotected
#define LIMEN_LUA_PCALLS 1

#if LIMEN_LUA_PCALLS
	#define LUA_FUN sol::protected_function
#else
	#define LUA_FUN sol::function
#endif


#include <climits> // (luaconf.h picks 64-bit integers by LLONG_MAX, which the Dreamcast's limits.h leaves undefined in C++)
#include <utility>
#include <sol/sol.hpp>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/init/init.h>
#include <limen/utils/string/ext.h>
#include <limen/ext/json/json.h>


namespace ext {
	namespace lua {
		class LIMEN_API Script {
		public:
			limen::stl::string file;
			sol::environment env;
		};
		extern LIMEN_API bool enabled;
		extern LIMEN_API sol::state state;
		extern LIMEN_API limen::stl::string main;
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, limen::stl::string> modules;
		struct OnInitialization {
			size_t id = 0;
			std::function<void()> function;
			std::function<void()> undo;
			bool ran = false;
		};
		extern LIMEN_API limen::stl::vector<OnInitialization>* onInitializationFunctions;
		struct OnBeforeMain {
			size_t id = 0;
			std::function<void()> function;
			std::function<void()> undo;
			bool ran = false;
		};
		extern LIMEN_API limen::stl::vector<OnBeforeMain>* beforeMainFunctions;

		void LIMEN_API initialize();
		void LIMEN_API terminate();
		// queued for the Lua state's initialization; returns a handle that offInitialization takes back. `undo` is called if the callback
		// already ran (an addon's Lua registration that can be taken out); without one a callback that ran cannot be undone.
		size_t LIMEN_API onInitialization( const std::function<void()>& function, const std::function<void()>& undo = {} );
		bool LIMEN_API offInitialization( size_t );
		// queued for after the state's global tables are made, before the main script runs; same handle and undo rule as onInitialization
		size_t LIMEN_API onBeforeMain( const std::function<void()>& function, const std::function<void()>& undo = {} );
		bool LIMEN_API offBeforeMain( size_t );
		
		// a script run as it loads, protected: an error is logged and it is refused, not the end of the program
		bool LIMEN_API run( const limen::stl::string& );
		
		ext::lua::Script LIMEN_API script( const limen::stl::string& );
		void LIMEN_API script( const limen::stl::string&, ext::lua::Script& );
		
		bool LIMEN_API run( const ext::lua::Script& );

		sol::table createTable();
		limen::stl::string sanitize( const limen::stl::string& dirty, int index = -1 );
		std::optional<ext::json::Value> encode( sol::table table );
		std::optional<sol::table> decode( const ext::json::Value& string );

		// a JSON value as Lua's (an object or an array a table, null nil) and back (what is none of these: null)
		sol::object LIMEN_API fromJson( const ext::json::Value& );
		ext::json::Value LIMEN_API toJson( const sol::object& );
	}
	namespace json {
		limen::stl::string LIMEN_API encode( const sol::table& table ); // by Lua's json.encode
	}
}

#include "lua.inl"

// the types bound by the Lua C API (native.h), declared to Sol for every file
#include "native.h"
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/transform.h>
LIMEN_LUA_NATIVE( pod, Vector2f )
LIMEN_LUA_NATIVE( pod, Vector3f )
LIMEN_LUA_NATIVE( pod, Vector4f ) // (pod::Quaternion<> is this type too)
LIMEN_LUA_NATIVE( pod, Matrix4f )
LIMEN_LUA_NATIVE( pod, Axes )
LIMEN_LUA_NATIVE( pod, Transform<> )
#include <limen/utils/math/physics.h>
LIMEN_LUA_NATIVE( pod, AABB )
LIMEN_LUA_NATIVE( pod, OBB )
LIMEN_LUA_NATIVE( pod, Sphere )
LIMEN_LUA_NATIVE( pod, Capsule )
LIMEN_LUA_NATIVE( pod, Plane )
LIMEN_LUA_NATIVE( pod, Ray )
LIMEN_LUA_NATIVE( pod, Collider )
LIMEN_LUA_NATIVE( pod, Constraint )
LIMEN_LUA_NATIVE( pod, PhysicsBody )
#include <limen/utils/time/time.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/mesh/mesh.h>
LIMEN_LUA_NATIVE( pod, Timer<> )
LIMEN_LUA_NATIVE( pod, Camera )
LIMEN_LUA_NATIVE( limen, Mesh )
LIMEN_LUA_NATIVE( limen, Mesh::View )
namespace pod { struct Material; }
LIMEN_LUA_NATIVE_DECLARE( pod, Material ) // (defined in usertypes/graph.cpp)
namespace limen { namespace gui { struct PanelHandle; } }
LIMEN_LUA_NATIVE_DECLARE( limen::gui, PanelHandle ) // (defined in usertypes/gui.cpp)
namespace limen { class Entity; } // (limen::Object is this type)
LIMEN_LUA_NATIVE_REFERENCES( limen, Entity ) // (defined in usertypes/object.cpp: object.h includes this header)
#else

#define LIMEN_LUA_REGISTER_USERTYPE_MEMBER(...)
#define LIMEN_LUA_REGISTER_USERTYPE(...)
#define LIMEN_LUA_REGISTER_COMPONENT(...)
#define LIMEN_LUA_REGISTER_USERTYPE_AND_COMPONENT(...)

#endif