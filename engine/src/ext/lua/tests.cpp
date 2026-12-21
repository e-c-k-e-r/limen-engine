// scripts' references to entities: `test Lua`
#include <uf/config.h>
#if UF_USE_LUA
#include <uf/ext/lua/lua.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

namespace {
	// a chunk run as a script runs, its first result; false where it raised an error
	bool run( const char* code, sol::object* out = nullptr ) {
		auto result = ext::lua::state.safe_script( code, sol::script_pass_on_error );
		if ( !result.valid() ) return false;
		if ( out ) *out = result.get<sol::object>();
		return true;
	}
}

// a script holding an entity, and one of its components, once the entity goes: using either is a Lua error, not freed memory; a lookup that finds
// nothing is nil (`test Lua`)
TEST_WHEN(Lua_AReferenceToAnEntityThatIsGoneIsAnError, !uf::scene::scenes.empty(), {
	auto& held = uf::scene::getCurrentScene().loadChild( "/light.json", true );
	ext::lua::state["zzHeld"] = &held;
	EXPECT_TRUE( run( "zzHeldTransform = zzHeld:getComponent( 'Transform' ) return zzHeld:name()" ) );
	held.queueDeletion();
	EXPECT_FALSE( run( "return zzHeld:name()" ) );
	EXPECT_FALSE( run( "return zzHeldTransform.position" ) );
	sol::object found;
	EXPECT_TRUE( run( "return entities.get( 4000000000 ) == nil and entities.currentScene():getParent() == nil", &found ) );
	EXPECT_TRUE( found.is<bool>() && found.as<bool>() );
	ext::lua::state["zzHeld"] = sol::lua_nil;
	ext::lua::state["zzHeldTransform"] = sol::lua_nil;
})

// Object( file ) makes an entity the scene owns, not one Lua's collector frees (`test Lua`)
TEST_WHEN(Lua_AnObjectMadeByAScriptIsTheScenes, !uf::scene::scenes.empty(), {
	sol::object uid;
	EXPECT_TRUE( run( "local made = Object( '/light.json' ) local uid = made:uid() made = nil collectgarbage() collectgarbage() return uid", &uid ) );
	auto* made = uid.is<size_t>() ? uf::Entity::find( uid.as<size_t>() ) : nullptr;
	EXPECT_TRUE( made && made->hasParent() && &made->getParent() == (uf::Entity*) &uf::scene::getCurrentScene() );
	if ( made ) made->as<uf::Object>().queueDeletion();
})
#endif
