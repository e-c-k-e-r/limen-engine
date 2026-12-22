#pragma once

#include <limen/config.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/ext/lua/lua.h>

namespace limen {
	namespace LuaBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		LIMEN_BEHAVIOR_DEFINE_TRAITS();
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<LUA_FUN> initialize;
			limen::stl::vector<LUA_FUN> tick;
			// per tick closure skip options: ent:bind("tick", fn, { sleeps = true })
			// returning exactly `false` sleeps until woken, a number sleeps that many seconds at most
			struct TickOptions {
				bool sleeps = false;
				uint32_t sleptAt = (uint32_t) -1; // the wake token it went to sleep at
			};
			limen::stl::vector<TickOptions> tickOptions;
			limen::stl::vector<LUA_FUN> render;
			limen::stl::vector<LUA_FUN> destroy;
			// each script's record pack/unpack, `scripts` counts those that ran
			struct Pack {
				LUA_FUN pack;
				LUA_FUN unpack;
			};
			limen::stl::vector<Pack> packs;
			size_t scripts = 0;
		);
	}
}