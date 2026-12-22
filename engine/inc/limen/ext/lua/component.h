#pragma once

#include <limen/config.h>
#if LIMEN_USE_LUA

// agony to try and get this included within "lua.h"

#include <limen/engine/object/object.h>
#include <limen/ext/lua/lua.h>
namespace ext {
	namespace lua {
		// component shenanigans
		using GetComponent = void(*)( lua_State*, limen::Object& ); // (pushes the component: a reference)

		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, GetComponent> componentGetters;
		// whether it has one (getComponent makes one where there is none)
		using HasComponent = bool(*)( limen::Object& );
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, HasComponent> componentCheckers;
		
		template<typename T>
		void getComponent( lua_State* L, limen::Object& self ) {
			ext::lua::native::pushRef<T>( L, &self.getComponent<T>(), self.uid() ); // gone with its entity
		}
		template<typename T>
		bool hasComponent( limen::Object& self ) { return self.hasComponent<T>(); }
	}
}

#endif