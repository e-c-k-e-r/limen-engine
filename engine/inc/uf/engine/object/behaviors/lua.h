#pragma once

#include <uf/config.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/ext/lua/lua.h>

namespace uf {
	namespace LuaBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::vector<LUA_FUN> initialize;
			uf::stl::vector<LUA_FUN> tick;
			// per tick closure skip options: ent:bind("tick", fn, { sleeps = true })
			// returning exactly `false` sleeps until woken, a number sleeps that many seconds at most
			struct TickOptions {
				bool sleeps = false;
				uint32_t sleptAt = (uint32_t) -1; // the wake token it went to sleep at
			};
			uf::stl::vector<TickOptions> tickOptions;
			uf::stl::vector<LUA_FUN> render;
			uf::stl::vector<LUA_FUN> destroy;
			// each script's record pack/unpack, `scripts` counts those that ran
			struct Pack {
				LUA_FUN pack;
				LUA_FUN unpack;
			};
			uf::stl::vector<Pack> packs;
			size_t scripts = 0;
		);
	}
}