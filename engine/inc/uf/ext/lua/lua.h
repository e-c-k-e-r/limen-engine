#pragma once

#include <uf/config.h>
#if UF_USE_LUA

#if UF_USE_LUAJIT
	#define SOL_LUAJIT 1
#endif

// only where C++ exceptions are off: LuaJIT raises a Lua error as a C++ exception, and with this Sol's trampolines are
// noexcept, so any error in a Sol-bound call (under pcall too) was std::terminate on the PC (the Dreamcast's Lua longjmps)
#if !defined(__cpp_exceptions) || UF_ENV_DREAMCAST
	#define SOL_NO_EXCEPTIONS 1
#endif

#if UF_ENV_DREAMCAST
	#define SOL_NO_THREAD_LOCAL 1
	#define UF_LUA_PCALLS 0
#else
	#define SOL_ALL_SAFETIES_ON 1
	#define UF_LUA_PCALLS 1
#endif

#if UF_LUA_PCALLS
	#define LUA_FUN sol::protected_function
#else
	#define LUA_FUN sol::function
#endif


#include <climits> // (luaconf.h picks 64-bit integers by LLONG_MAX, which the Dreamcast's limits.h leaves undefined in C++)
#include <sol/sol.hpp>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/string/ext.h>
#include <uf/ext/json/json.h>

namespace uf { class Serializer; }

namespace pod {
	struct UF_API LuaScript {
		uf::stl::string file;
		sol::environment env;
	};
}

namespace ext {
	namespace lua {
		extern UF_API bool enabled;
		extern UF_API sol::state state;
		extern UF_API uf::stl::string main;
		extern UF_API uf::stl::unordered_map<uf::stl::string, uf::stl::string> modules;
		extern UF_API uf::stl::vector<std::function<void()>>* onInitializationFunctions;

		void UF_API initialize();
		void UF_API terminate();
		void UF_API onInitialization( const std::function<void()>& );
		
		bool UF_API run( const uf::stl::string&, bool = UF_LUA_PCALLS );
		
		pod::LuaScript UF_API script( const uf::stl::string& );
		void UF_API script( const uf::stl::string&, pod::LuaScript& );
		
		bool UF_API run( const pod::LuaScript&, bool = UF_LUA_PCALLS );

		sol::table createTable();
		uf::stl::string sanitize( const uf::stl::string& dirty, int index = -1 );
		std::optional<ext::json::Value> encode( sol::table table );
		std::optional<sol::table> decode( const ext::json::Value& string );

		uf::Serializer UF_API toSerializer( const sol::table& ); // the table through Lua's json.encode
		// a JSON value as Lua's (an object or an array a table, null nil) and back (what is none of these: null)
		sol::object UF_API fromJson( const ext::json::Value& );
		ext::json::Value UF_API toJson( const sol::object& );
	}
	namespace json {
		uf::stl::string UF_API encode( const sol::table& table ); // by Lua's json.encode
	}
}

#include "lua.inl"

// the types bound by the Lua C API (native.h), declared to Sol for every file
#include "native.h"
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/transform.h>
UF_LUA_NATIVE( pod, Vector3f )
UF_LUA_NATIVE( pod, Vector4f ) // (pod::Quaternion<> is this type too)
UF_LUA_NATIVE( pod, Matrix4f )
UF_LUA_NATIVE( pod, Axes )
UF_LUA_NATIVE( pod, Transform<> )
#include <uf/utils/math/physics.h>
UF_LUA_NATIVE( pod, AABB )
UF_LUA_NATIVE( pod, OBB )
UF_LUA_NATIVE( pod, Sphere )
UF_LUA_NATIVE( pod, Capsule )
UF_LUA_NATIVE( pod, Plane )
UF_LUA_NATIVE( pod, Ray )
UF_LUA_NATIVE( pod, Collider )
UF_LUA_NATIVE( pod, CollisionEvent )
UF_LUA_NATIVE( pod, Constraint )
UF_LUA_NATIVE( pod, PhysicsBody )
#include <uf/utils/time/time.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/mesh/mesh.h>
UF_LUA_NATIVE( uf, Timer<> )
UF_LUA_NATIVE( uf, Camera )
UF_LUA_NATIVE( uf, Mesh )
UF_LUA_NATIVE( uf, Mesh::View )
UF_LUA_NATIVE( pod, DrawCommand )
UF_LUA_NATIVE( pod, Instance )
UF_LUA_NATIVE( pod, Primitive )
namespace pod { struct Graph; struct Material; }
UF_LUA_NATIVE_DECLARE( pod, Graph ) // (defined in usertypes/graph.cpp)
UF_LUA_NATIVE_DECLARE( pod, Material )
namespace uf { namespace sound { struct Wave; } }
UF_LUA_NATIVE_DECLARE( uf::sound, Wave ) // (defined in usertypes/graph.cpp)
namespace uf { namespace gui { struct PanelHandle; } }
UF_LUA_NATIVE_DECLARE( uf::gui, PanelHandle ) // (defined in usertypes/gui.cpp)
namespace uf { class Entity; } // (uf::Object is this type)
UF_LUA_NATIVE_REFERENCES( uf, Entity ) // (defined in usertypes/object.cpp: object.h includes this header)
#else

#define UF_LUA_REGISTER_USERTYPE_MEMBER(...)
#define UF_LUA_REGISTER_USERTYPE(...)
#define UF_LUA_REGISTER_COMPONENT(...)
#define UF_LUA_REGISTER_USERTYPE_AND_COMPONENT(...)

#endif