#include <limen/ext/lua/io.h>
#if LIMEN_USE_LUA
#include <limen/engine/io/io.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/io/fmt.h>

#include <cmath>

namespace {
	using namespace ext::lua::native;
	using Kind = limen::io::Kind;

	// parameters to and from Lua: nil none, a boolean, an integer, a number, a string, a Vector3f or a table of three numbers
	void pushParameter( lua_State* L, const limen::io::Parameter& p ) {
		switch ( p.kind ) {
			case Kind::BOOL: lua_pushboolean( L, p.boolean ); return;
			case Kind::INT: lua_pushinteger( L, (lua_Integer) p.integer ); return;
			case Kind::FLOAT: lua_pushnumber( L, (lua_Number) p.number ); return;
			case Kind::VECTOR: push<pod::Vector3f>( L, p.vector ); return;
			case Kind::STRING: case Kind::ANY: if ( !p.text.empty() ) { lua_pushlstring( L, p.text.data(), p.text.size() ); return; } break;
			default: break;
		}
		lua_pushnil( L );
	}
	limen::io::Parameter parameterAt( lua_State* L, int i ) {
		switch ( lua_type( L, i ) ) {
			case LUA_TBOOLEAN: return limen::io::Parameter::of( (bool) lua_toboolean( L, i ) );
			case LUA_TNUMBER: {
			#if LUA_VERSION_NUM >= 503
				if ( lua_isinteger( L, i ) ) return limen::io::Parameter::of( (int32_t) lua_tointeger( L, i ) );
			#else
				const double n = lua_tonumber( L, i );
				if ( n == std::floor( n ) && std::fabs( n ) < 2147483647.0 ) return limen::io::Parameter::of( (int32_t) n );
			#endif
				return limen::io::Parameter::of( (float) lua_tonumber( L, i ) );
			}
			case LUA_TSTRING: { size_t n = 0; const char* s = lua_tolstring( L, i, &n ); return limen::io::Parameter( limen::stl::string( s, n ) ); }
			case LUA_TUSERDATA: if ( auto* v = to<pod::Vector3f>( L, i ) ) return limen::io::Parameter::of( *v ); break;
			case LUA_TTABLE: {
				pod::Vector3f v = {};
				bool all = true;
				for ( int k = 0; k < 3; ++k ) {
					lua_rawgeti( L, i, k + 1 );
					all = all && lua_type( L, -1 ) == LUA_TNUMBER;
					v[k] = (float) lua_tonumber( L, -1 );
					lua_pop( L, 1 );
				}
				if ( all ) return limen::io::Parameter::of( v );
			} break;
			default: break;
		}
		return {};
	}
	// an entity as a script names it: a uid, or the entity
	size_t uidAt( lua_State* L, int i ) {
		if ( lua_type( L, i ) == LUA_TNUMBER ) return (size_t) lua_tointeger( L, i );
		if ( auto* e = to<limen::Object>( L, i ) ) return e->uid();
		return 0;
	}
	void setString( lua_State* L, const char* key, const limen::stl::string& value ) { lua_pushlstring( L, value.data(), value.size() ); lua_setfield( L, -2, key ); }
	void setUid( lua_State* L, const char* key, size_t uid ) { if ( uid ) { lua_pushinteger( L, (lua_Integer) uid ); lua_setfield( L, -2, key ); } }
	void pushMessage( lua_State* L, const limen::io::Message& message ) {
		lua_createtable( L, 0, 6 );
		setString( L, "input", message.input );
		pushParameter( L, message.parameter ); lua_setfield( L, -2, "parameter" );
		setUid( L, "activator", message.activator );
		setUid( L, "caller", message.caller );
		if ( !message.from.empty() ) setString( L, "from", message.from );
		if ( !message.relation.empty() ) setString( L, "relation", message.relation );
	}
	// { relation, target, data = { input, parameter, delay, times } }
	void pushLink( lua_State* L, const limen::io::Link& link ) {
		lua_createtable( L, 0, 5 );
		setString( L, "relation", link.relation );
		setString( L, "target", link.target );
		lua_createtable( L, 0, 4 );
		if ( !link.input.empty() ) setString( L, "input", link.input );
		if ( !link.parameter.empty() ) setString( L, "parameter", link.parameter );
		lua_pushnumber( L, link.delay ); lua_setfield( L, -2, "delay" );
		lua_pushinteger( L, link.times ); lua_setfield( L, -2, "times" );
		lua_setfield( L, -2, "data" );
	}
	limen::stl::string stringAt( lua_State* L, int i ) { size_t n = 0; const char* s = lua_type( L, i ) == LUA_TSTRING ? lua_tolstring( L, i, &n ) : nullptr; return s ? limen::stl::string( s, n ) : limen::stl::string(); }
	// the current scene's
	limen::io::State* currentState() { return limen::scene::scenes.empty() ? nullptr : limen::io::stateOf( limen::scene::current().uid(), false ); }
}

int ext::lua::io::inputs( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	luaL_checktype( L, 2, LUA_TTABLE );
	limen::io::attach( self );
	lua_pushnil( L );
	while ( lua_next( L, 2 ) != 0 ) {
		const int value = lua_gettop( L );
		if ( lua_type( L, value - 1 ) == LUA_TSTRING ) {
			limen::io::Input input;
			input.name = stringAt( L, value - 1 );
			int function = 0;
			if ( lua_type( L, value ) == LUA_TFUNCTION ) function = value;
			else if ( lua_type( L, value ) == LUA_TTABLE ) {
				lua_rawgeti( L, value, 1 );
				if ( lua_type( L, -1 ) == LUA_TFUNCTION ) function = lua_gettop( L );
				lua_rawgeti( L, value, 2 ); input.description = stringAt( L, -1 ); lua_pop( L, 1 );
				lua_getfield( L, value, "kind" ); if ( lua_type( L, -1 ) == LUA_TSTRING ) input.kind = limen::io::kindOf( stringAt( L, -1 ) ); lua_pop( L, 1 );
			}
			if ( function ) {
				LUA_FUN fun( L, function );
				input.handler = [fun]( limen::Entity&, const limen::io::Message& message ) {
					lua_State* S = ext::lua::state.lua_state();
					pushMessage( S, message );
					sol::table table = sol::stack::pop<sol::table>( S );
					auto result = fun( table );
				#if LIMEN_LUA_PCALLS
					if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "{}", err.what() ); }
				#endif
				};
				limen::io::declare( self, input );
			} else LIMEN_MSG_ERROR( "Lua: the input {} of {} has no function", input.name, self.name() );
		}
		lua_settop( L, value - 1 ); // keep the key for lua_next
	}
	return 0;
}
int ext::lua::io::outputs( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	luaL_checktype( L, 2, LUA_TTABLE );
	limen::io::attach( self );
	lua_pushnil( L );
	while ( lua_next( L, 2 ) != 0 ) {
		const int value = lua_gettop( L );
		if ( lua_type( L, value - 1 ) == LUA_TSTRING ) {
			limen::io::Output output;
			output.name = stringAt( L, value - 1 );
			if ( lua_type( L, value ) == LUA_TSTRING ) output.description = stringAt( L, value );
			else if ( lua_type( L, value ) == LUA_TTABLE ) {
				lua_rawgeti( L, value, 1 ); output.description = stringAt( L, -1 ); lua_pop( L, 1 );
				lua_getfield( L, value, "kind" ); if ( lua_type( L, -1 ) == LUA_TSTRING ) output.kind = limen::io::kindOf( stringAt( L, -1 ) ); lua_pop( L, 1 );
			}
			limen::io::declare( self, output );
		}
		lua_settop( L, value - 1 );
	}
	return 0;
}
int ext::lua::io::fire( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	const auto output = stringAt( L, 2 );
	if ( output.empty() ) return luaL_error( L, "fire( output, parameter, activator ): an output's name" );
	limen::io::fire( self, output, parameterAt( L, 3 ), uidAt( L, 4 ) );
	return 0;
}
int ext::lua::io::broadcast( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	limen::stl::vector<limen::stl::string> relations;
	if ( lua_type( L, 2 ) == LUA_TSTRING ) relations.emplace_back( stringAt( L, 2 ) );
	else if ( lua_type( L, 2 ) == LUA_TTABLE ) {
		for ( int i = 1; ; ++i ) {
			lua_rawgeti( L, 2, i );
			const bool isString = lua_type( L, -1 ) == LUA_TSTRING;
			if ( isString ) relations.emplace_back( stringAt( L, -1 ) );
			lua_pop( L, 1 );
			if ( !isString ) break;
		}
	}
	const auto message = stringAt( L, 3 );
	if ( relations.empty() || message.empty() ) return luaL_error( L, "broadcast( relation or { relations }, message, activator, delay )" );
	limen::io::broadcast( self, relations, message, {}, uidAt( L, 4 ), lua_type( L, 5 ) == LUA_TNUMBER ? (float) lua_tonumber( L, 5 ) : 0.0f );
	return 0;
}
int ext::lua::io::input( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	limen::io::Message message;
	message.input = stringAt( L, 2 );
	if ( message.input.empty() ) return luaL_error( L, "input( name, parameter, activator )" );
	message.parameter = parameterAt( L, 3 );
	message.activator = uidAt( L, 4 );
	limen::io::input( self, message );
	return 0;
}
int ext::lua::io::links( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	const auto found = limen::io::linksOf( self, stringAt( L, 2 ) );
	lua_createtable( L, (int) found.size(), 0 );
	for ( size_t i = 0; i < found.size(); ++i ) { pushLink( L, *found[i] ); lua_rawseti( L, -2, (int) i + 1 ); }
	return 1;
}
int ext::lua::io::incoming( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	const auto found = limen::io::incoming( self, stringAt( L, 2 ) );
	lua_createtable( L, (int) found.size(), 0 );
	for ( size_t i = 0; i < found.size(); ++i ) {
		pushLink( L, *found[i].link );
		if ( found[i].source ) { pushRef<limen::Entity>( L, found[i].source ); lua_setfield( L, -2, "source" ); }
		if ( !found[i].from.empty() ) setString( L, "from", found[i].from );
		lua_rawseti( L, -2, (int) i + 1 );
	}
	return 1;
}
int ext::lua::io::link( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	ext::json::Value json;
	json["relation"] = stringAt( L, 2 );
	json["target"] = stringAt( L, 3 );
	if ( lua_type( L, 4 ) == LUA_TTABLE ) json["data"] = ext::lua::toJson( sol::stack::get<sol::object>( L, 4 ) );
	limen::io::Link parsed;
	if ( !limen::io::linkOf( json, parsed ) ) return luaL_error( L, "link( relation, target, data ): a relation" );
	limen::io::addLink( self, parsed );
	return 0;
}
int ext::lua::io::unlink( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	lua_pushinteger( L, (lua_Integer) limen::io::removeLinks( self, stringAt( L, 2 ), stringAt( L, 3 ) ) );
	return 1;
}
int ext::lua::io::id( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	const auto id = limen::io::idOf( self );
	if ( id.empty() ) lua_pushnil( L ); else lua_pushlstring( L, id.data(), id.size() );
	return 1;
}
int ext::lua::io::find( lua_State* L ) {
	limen::stl::string name, kind;
	pod::Vector3f at = {};
	float radius = -1.0f;
	if ( lua_type( L, 1 ) == LUA_TTABLE ) {
		lua_getfield( L, 1, "name" ); name = stringAt( L, -1 ); lua_pop( L, 1 );
		lua_getfield( L, 1, "class" ); kind = stringAt( L, -1 ); lua_pop( L, 1 );
		lua_getfield( L, 1, "within" );
		if ( lua_type( L, -1 ) == LUA_TTABLE ) {
			lua_rawgeti( L, -1, 1 ); const auto place = parameterAt( L, -1 ); lua_pop( L, 1 );
			lua_rawgeti( L, -1, 2 ); radius = lua_type( L, -1 ) == LUA_TNUMBER ? (float) lua_tonumber( L, -1 ) : -1.0f; lua_pop( L, 1 );
			at = place.kind == Kind::VECTOR ? place.vector : pod::Vector3f{};
		}
		lua_pop( L, 1 );
	} else name = stringAt( L, 1 );
	lua_newtable( L );
	auto* state = currentState();
	if ( !state ) return 1;
	const auto found = limen::io::find( *state, name, kind, at, radius );
	for ( size_t i = 0; i < found.size(); ++i ) { pushRef<limen::Entity>( L, found[i] ); lua_rawseti( L, -2, (int) i + 1 ); }
	return 1;
}
int ext::lua::io::byId( lua_State* L ) {
	auto* state = currentState();
	auto* near = to<limen::Object>( L, 2 ); // "#key" resolves in its file, else any file's
	const auto id = near ? limen::io::idOf( *near ) : limen::stl::string();
	auto* found = state ? limen::io::byId( *state, stringAt( L, 1 ), limen::description::split( id ).first ) : nullptr;
	if ( found ) pushRef<limen::Entity>( L, found ); else lua_pushnil( L );
	return 1;
}

#endif
