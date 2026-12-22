#pragma once

#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA

// an entity's inputs and outputs, declared and used from a script (limen::io)
//
//	ent:inputs{
//		Open = function( msg ) end,                                   -- msg.input, msg.parameter, msg.activator, msg.caller, msg.from, msg.relation
//		SetSpeed = { function( msg ) end, "how fast it moves", kind = "float" }, -- { handler, description, kind }: its parameter converted to that kind
//	}
//	ent:outputs{ OnOpen = "when it is all the way open", OutValue = { "its value", kind = "float" } }
//	ent:fire( "OnOpen", parameter, activator )       -- along its links of that relation (a link without a parameter gives this one)
//	ent:broadcast( { "SwitchLink" }, "TurnOn", activator, delay ) -- a message along its links of these relations (a link that names no input delivers it)
//	ent:input( "Open", parameter, activator )        -- to it, as any input is
//	ent:links( relation ), ent:incoming( relation )  -- { relation, target, data = { input, parameter, delay, times, ... } } (incoming: source, from)
//	ent:link( relation, target, data ), ent:unlink( relation, target )
//	ent:id()                                          -- its persistent ID (file#key), nil if none
//	entities.find{ name = "door*", class = "func_door", within = { position, radius } }, entities.byId( id, entity ) -- ("#key": in entity's file, else any's)
namespace ext {
	namespace lua {
		namespace io {
			int LIMEN_API inputs( lua_State* );
			int LIMEN_API outputs( lua_State* );
			int LIMEN_API fire( lua_State* );
			int LIMEN_API broadcast( lua_State* );
			int LIMEN_API input( lua_State* );
			int LIMEN_API links( lua_State* );
			int LIMEN_API incoming( lua_State* );
			int LIMEN_API link( lua_State* );
			int LIMEN_API unlink( lua_State* );
			int LIMEN_API id( lua_State* );
			int LIMEN_API find( lua_State* );
			int LIMEN_API byId( lua_State* );
		}
	}
}

#endif
