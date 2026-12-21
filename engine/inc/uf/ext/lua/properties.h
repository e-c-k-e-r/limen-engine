#pragma once

#include <uf/ext/lua/lua.h>
#if UF_USE_LUA

namespace ext {
	namespace lua {
		// ent:properties( name, declaration, changed ): a script's own uf::property::Declared table, declared once per script, values read from the
		// entity's description; returns a view: props.speed, props.speed = 5, props.sounds.open; with only a name, the existing view or nil
		//
		//	local props = ent:properties( "door", {
		//		speed = { 100.0, "how fast it moves", min = 0 },                 -- { default, description, options }
		//		axis = { nil, "what it turns about (none: it slides)", kind = "vec3" }, -- no default: nil until set
		//		mode = { "slide", "how it moves", among = { "slide", "rotate" } },
		//		sounds = { open = { "doors/default_move.wav", "as it opens", was = "valve.noise1" } }, -- a group: door.sounds.open, or an older file's valve.noise1
		//	}, function( name, value ) end ) -- called per change, from the editor, console or a set
		//
		// kinds, else the default's: bool, int, float, string, vec2, vec3, vec4, colour, list, json; `named = { point = 1, spot = 2 }` an int set by name
		int UF_API properties( lua_State* );
	}
}

#endif
