#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/engine/entity/entity.h>
#include <limen/utils/memory/unordered_set.h>

namespace {
	// the metatables of the types bound here, made once at initialization on the main thread
	limen::stl::unordered_set<const void*>& natives() { static limen::stl::unordered_set<const void*> metas; return metas; }
}
bool ext::lua::native::alive( size_t uid ) { return limen::Entity::find( uid ) != nullptr; }
size_t ext::lua::native::uidOf( const limen::Entity* entity ) { return entity ? entity->uid() : 0; }
void ext::lua::native::markNative( const void* meta ) { ::natives().insert( meta ); }
bool ext::lua::native::isNative( const void* meta ) { return ::natives().count( meta ) > 0; }

// a name in a type's table: a method (returned), or a Field (read from the userdata's object)
int ext::lua::native::index( lua_State* L ) {
	lua_pushvalue( L, 2 );
	lua_rawget( L, lua_upvalueindex( 1 ) );
	if ( lua_type( L, -1 ) == LUA_TLIGHTUSERDATA ) {
		const auto* field = static_cast<const Field*>( lua_touserdata( L, -1 ) );
		const size_t owner = ownerAt( L, 1 );
		if ( owner && !alive( owner ) ) return luaL_error( L, "a field of an entity that is gone" );
		void* self = *static_cast<void**>( lua_touserdata( L, 1 ) ); // (a userdata starts with the pointer to its object)
		lua_pop( L, 1 );
		field->get( L, static_cast<unsigned char*>( self ) + field->offset, owner );
	}
	return 1;
}
int ext::lua::native::newindex( lua_State* L ) {
	lua_pushvalue( L, 2 );
	lua_rawget( L, lua_upvalueindex( 1 ) );
	if ( lua_type( L, -1 ) != LUA_TLIGHTUSERDATA ) return luaL_error( L, "no field '%s' to set", lua_type( L, 2 ) == LUA_TSTRING ? lua_tostring( L, 2 ) : "?" );
	const auto* field = static_cast<const Field*>( lua_touserdata( L, -1 ) );
	if ( const size_t owner = ownerAt( L, 1 ); owner && !alive( owner ) ) return luaL_error( L, "a field of an entity that is gone" );
	void* self = *static_cast<void**>( lua_touserdata( L, 1 ) );
	lua_pop( L, 1 );
	field->set( L, 3, static_cast<unsigned char*>( self ) + field->offset );
	return 0;
}
#endif
