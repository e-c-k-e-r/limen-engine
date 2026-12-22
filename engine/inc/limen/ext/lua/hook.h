#pragma once

#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/hook/hook.h>

// hooks and scripts, one bridge for every payload, by its type's property table (limen::property::Described):
// a script's handler hears any payload: a described one as a plain table built through its table and read back into it after the handler
// (a copy: the caller's struct dies with the call), a script's value as itself, a notification as nothing; a payload with no table is C++'s only
// a script's call sends what the name's hooks take made from its table, nothing to a name of notifications, or, to a name no hook types, the
// script's value itself, for scripts
//
//	ent:addHook( "entity:Use.%UID%", function( use ) if use.user == ent:uid() then ... end end )
//	ent:callHook( "sound:Emit.%UID%", { filename = "/ui/x.ogg", volume = "sfx" } ) -- its hook is given an Emit
namespace ext {
	namespace lua {
		// a script's value as a payload, held by the registry: one a script sends to scripts, a script's handler's return
		struct LIMEN_API Reference { sol::object value; };
		// a hook of any payload calling a script's function
		pod::Hook::function_t LIMEN_API handler( const LUA_FUN& );
		// what a script's call of a name sends (empty: nothing); false: none can be, its payload is C++'s only (said)
		bool LIMEN_API payload( const limen::hook::name_t&, const sol::object&, pod::Hook::userdata_t& );
		// the first result a script can take: a script's return as itself, a described one as a table; nil if none
		sol::object LIMEN_API result( const limen::hook::return_t& );
	}
}

#endif
