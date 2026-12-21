#pragma once

#include <uf/config.h>
#if UF_USE_LUA

// agony to try and get this included within "lua.h"

#include <uf/engine/object/object.h>
#include <uf/ext/lua/lua.h>
namespace ext {
	namespace lua {
		// component shenanigans
		using GetComponent = void(*)( lua_State*, uf::Object& ); // (pushes the component: a reference)

		extern UF_API uf::stl::unordered_map<uf::stl::string, GetComponent> componentGetters;
		// whether it has one (getComponent makes one where there is none)
		using HasComponent = bool(*)( uf::Object& );
		extern UF_API uf::stl::unordered_map<uf::stl::string, HasComponent> componentCheckers;
		
		template<typename T>
		void getComponent( lua_State* L, uf::Object& self ) {
			ext::lua::native::pushRef<T>( L, &self.getComponent<T>(), self.getUid() ); // gone with its entity
		}
		template<typename T>
		bool hasComponent( uf::Object& self ) { return self.hasComponent<T>(); }
	}
}

#endif