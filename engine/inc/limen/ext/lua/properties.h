#pragma once

#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/engine/property/property.h>

namespace ext {
	namespace lua {
		// ent:properties( name, declaration, changed ): a script's own limen::property::Declared table, declared once per script, values read from the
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
		int LIMEN_API properties( lua_State* );

		// a described struct (limen::property::Described) as a plain table, each property at its path (groups nested), typed as a script's declared
		// ones are: named numbers by name, vec3 and vec4 of floats as Vector3f and Vector4f, an entity its Object (one gone: nil, said), unset nil;
		// what has no typed form (a map, a list, an optional) by its JSON
		void LIMEN_API pushDescribed( lua_State*, const limen::property::Table&, const void* object );
		// a table's values into a described struct, each at its property's path; what it lacks, or gives of the wrong kind, is left as it is
		void LIMEN_API fromTable( const limen::property::Table&, void* object, const sol::table& );
	}
}

#endif
