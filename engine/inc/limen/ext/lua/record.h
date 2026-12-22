#pragma once

// a script's value in an entity record, as bytes

#include <limen/config.h>

#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#include <limen/engine/record/record.h>

namespace ext {
	namespace lua {
		// nil, booleans, numbers, strings, tables up to `depth` and Objects (by persistent ID, Writer::entity); false for anything else (a function, other
		// userdata)
		bool LIMEN_API pack( const sol::object& value, limen::record::Writer& writer, int depth = 6 );
		// What was packed: nil when the reader is not ok
		sol::object LIMEN_API unpack( limen::record::Reader& reader, sol::state_view state, int depth = 6 );
	}
}
#endif
