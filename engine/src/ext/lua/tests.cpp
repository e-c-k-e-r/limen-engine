// scripts' references to entities: `test Lua`
#include <limen/config.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/object/object.h>
#include <limen/engine/property/property.h>
#include <limen/utils/tests/tests.h>

namespace {
	// a chunk run as a script runs, its first result; false where it raised an error
	bool run( const char* code, sol::object* out = nullptr ) {
		auto result = ext::lua::state.safe_script( code, sol::script_pass_on_error );
		if ( !result.valid() ) return false;
		if ( out ) *out = result.get<sol::object>();
		return true;
	}
	bool yes( const char* code ) { sol::object out; return run( code, &out ) && out.is<bool>() && out.as<bool>(); }

	// a payload as a script sees it: a group, a vector, a named number, an entity (named apart from the hook tests' own: CTTI hashes a type by
	// its name, an anonymous namespace's too)
	struct ScriptSaid {
		limen::stl::string text;
		int32_t count = 0;
		pod::Vector3f at{};
		struct { float weight = NAN; } heavy;
		int32_t kind = 1;
		pod::Resolvable<limen::Entity> who;
		static const limen::property::Table& properties() {
			using Self = ScriptSaid;
			static const auto table = limen::property::table<Self>( "said", {
				LIMEN_PROPERTY( text, "text", "" ),
				LIMEN_PROPERTY( count, "count", "" ),
				LIMEN_PROPERTY( at, "at", "" ),
				LIMEN_PROPERTY( heavy.weight, "heavy.weight", "" ),
				LIMEN_PROPERTY( kind, "kind", "" ).named( { { "small", 1 }, { "large", 2 } } ),
				LIMEN_PROPERTY( who, "who", "" ),
			} );
			return table;
		}
	};
	struct ScriptUnsaid { int32_t bytes = 0; }; // no table: C++'s only
}

// a script reaches the engine through its tables and nothing past them: no native code (ffi, package's loaders), no file read past the VFS, no
// bytecode (which LuaJIT runs unchecked), and not the add-on manager's settings (which native libraries the user trusts)
TEST(Lua_AScriptHasNoWayToNativeCode, {
	EXPECT_TRUE( yes( "return ffi == nil and jit == nil and dofile == nil and loadfile == nil and ( package == nil or package.loadlib == nil )" ) );
	EXPECT_TRUE( yes( "return loadstring( 'return 1 + 1' )() == 2 and load( 'return 2' )() == 2" ) );
	EXPECT_TRUE( yes( "return load( string.dump( function() return 1 end ) ) == nil and loadstring( string.dump( function() return 1 end ) ) == nil" ) );
	EXPECT_TRUE( yes( "return load( string.dump( function() return 1 end ), 'x', 'b' ) == nil" ) );
	EXPECT_TRUE( yes( "return settings.set( 'engine.addons.trusted', { [ 'addons://x/x.so' ] = '0' } ) ~= '' and settings.set( 'engine', {} ) ~= ''" ) );
	// what the engine runs (a script file, a description's code) is text too
	sol::object out;
	EXPECT_TRUE( run( "return string.dump( function() return 7 end )", &out ) && out.is<limen::stl::string>() );
	EXPECT_FALSE( ext::lua::run( out.as<limen::stl::string>() ) ); // (an error said: refused)
})

// a hook's payload crosses to and from a script by its property table: a script's handler is given a plain table and what it writes there reaches
// its caller; a script's call makes what the name's hooks take from its table; to a name no hook types, the script's value itself; a notification
// carries nothing; a payload with no table never reaches a script (`test Lua`)
TEST(Lua_AHooksPayloadCrossesByItsPropertyTable, {
	limen::Object entity;
	entity.setUid();
	ext::lua::state["zzHooked"] = &entity;
	EXPECT_TRUE( run( R"(
		zzHeard = {}
		zzHooked:addHook( "test:Lua.Said.%UID%", function( said )
			zzHeard = { text = said.text, count = said.count, y = said.at.y, weight = said.heavy.weight, kind = said.kind, who = said.who and said.who:uid() or 0 }
			said.count = said.count + 1
			said.kind = "large"
		end )
	)" ) );
	ScriptSaid said{ "hello", 41, { 1, 2, 3 } };
	said.who = entity.resolvable();
	entity.callHook( "test:Lua.Said.%UID%", said );
	EXPECT_TRUE( yes( "return zzHeard.text == 'hello' and zzHeard.count == 41 and zzHeard.y == 2 and zzHeard.weight == nil and zzHeard.kind == 'small' and zzHeard.who == zzHooked:uid()" ) );
	EXPECT_EQ( said.count, 42 );
	EXPECT_EQ( said.kind, 2 );
	// typed by a C++ hook: a script's table made into it
	ScriptSaid made;
	auto typed = entity.addHook( "test:Lua.Said.%UID%", [&]( ScriptSaid& s ){ made = s; } );
	EXPECT_TRUE( typed != 0 );
	EXPECT_TRUE( run( "zzHooked:callHook( 'test:Lua.Said.%UID%', { text = 'back', at = { 4, 5, 6 }, who = zzHooked, count = 1, unknown = true } )" ) );
	EXPECT_EQ( made.text, limen::stl::string( "back" ) );
	EXPECT_FLOAT_EQ( made.at.z, 6.0f );
	EXPECT_EQ( made.who.uid, entity.uid() );
	EXPECT_EQ( made.count, 2 ); // the script's handler heard it first
	// script to script: the table itself, and a notification is nothing
	EXPECT_TRUE( yes( R"(
		zzHooked:addHook( "test:Lua.Script.%UID%", function( t ) zzScript = t end )
		local sent = { value = 7 }
		zzHooked:callHook( "test:Lua.Script.%UID%", sent )
		zzHooked:addHook( "test:Lua.Told.%UID%", function( t ) zzTold = t == nil end )
		zzHooked:callHook( "test:Lua.Told.%UID%" )
		return zzScript == sent and zzTold == true
	)" ) );
	// a script's return
	sol::object asked;
	EXPECT_TRUE( run( "zzAsked = hook.add( 'test:Lua.Asked', function( t ) return t.n * 2 end ) return hook.call( 'test:Lua.Asked', { n = 21 } )", &asked ) );
	EXPECT_TRUE( asked.is<double>() && asked.as<double>() == 42.0 );
	// C++'s only: its script hooks are not called
	EXPECT_TRUE( run( "zzUnsaid = false zzHooked:addHook( 'test:Lua.Unsaid.%UID%', function() zzUnsaid = true end )" ) );
	entity.callHook( "test:Lua.Unsaid.%UID%", ScriptUnsaid{} );
	EXPECT_TRUE( yes( "return zzUnsaid == false" ) );

	sol::object uid = ext::lua::state["zzAsked"];
	if ( uid.is<size_t>() ) limen::hook::remove( "test:Lua.Asked", uid.as<size_t>() );
	entity.unhook();
	for ( const char* global : { "zzHooked", "zzHeard", "zzScript", "zzTold", "zzAsked", "zzUnsaid" } ) ext::lua::state[global] = sol::lua_nil;
})

// a script holding an entity, and one of its components, once the entity goes: using either is a Lua error, not freed memory; a lookup that finds
// nothing is nil (`test Lua`)
TEST_WHEN(Lua_AReferenceToAnEntityThatIsGoneIsAnError, !limen::scene::scenes.empty(), {
	auto& held = limen::scene::current().loadChild( "/light.json", true );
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
TEST_WHEN(Lua_AnObjectMadeByAScriptIsTheScenes, !limen::scene::scenes.empty(), {
	sol::object uid;
	EXPECT_TRUE( run( "local made = Object( '/light.json' ) local uid = made:uid() made = nil collectgarbage() collectgarbage() return uid", &uid ) );
	auto* made = uid.is<size_t>() ? limen::Entity::find( uid.as<size_t>() ) : nullptr;
	EXPECT_TRUE( made && made->hasParent() && &made->getParent() == (limen::Entity*) &limen::scene::current() );
	if ( made ) made->as<limen::Object>().queueDeletion();
})

TEST(Lua_OnInitializationHandlesCanBeDropped, {
	int ran = 0, undone = 0;
	const size_t id = ext::lua::onInitialization( [&]{ ++ran; }, [&]{ ++undone; } );
	EXPECT_TRUE( id != 0 );
	EXPECT_TRUE( ext::lua::offInitialization( id ) );
	EXPECT_EQ( ran, 0 ); // dropped before the state ran it
	EXPECT_EQ( undone, 0 );
	EXPECT_FALSE( ext::lua::offInitialization( id ) );
})

TEST(Lua_BeforeMainHandlesCanBeDroppedBeforeTheyRun, {
	int ran = 0;
	const size_t id = ext::lua::onBeforeMain( [&]{ ++ran; } );
	EXPECT_TRUE( id != 0 );
	EXPECT_TRUE( ext::lua::offBeforeMain( id ) );
	EXPECT_EQ( ran, 0 );
	EXPECT_FALSE( ext::lua::offBeforeMain( id ) );
})

TEST(Lua_TheAddonTableListsAndControlsAddons, {
	EXPECT_TRUE( yes( "return type(addon) == 'table' and type(addon.list()) == 'table' and addon.refresh() == nil and addon.enabled('zz_no_such_addon') == false and addon.load('zz_no_such_addon') == false" ) );
})

// a script with an error, run as it loads, is refused, and a callback's error is logged: the program goes on (the Dreamcast's ran both
// unprotected, and an error was its end)
TEST(Lua_AnErrorIsLoggedNotFatal, {
	EXPECT_FALSE( ext::lua::run( "local t = nil; return t.field" ) );
	EXPECT_TRUE( yes( "hook.add( 'zz:Lua.Fails', function() local t = nil; return t.field end ); hook.call( 'zz:Lua.Fails', {} ); return true" ) );
	EXPECT_TRUE( yes( "return 1 + 1 == 2" ) );
})

// the lists made for scripts are sequences of what they list, nothing else in them (Sol's add, luaL_ref, kept its free list in the table: a
// number among the Dreamcast's settings, its Settings menu an error)
TEST(Lua_ListsAreSequencesOfWhatTheyList, {
	EXPECT_TRUE( yes( "local d = settings.declared(); if #d == 0 then return false end; local n = 0; for k, v in pairs( d ) do n = n + 1; if type( k ) ~= 'number' or type( v ) ~= 'table' or type( v.name ) ~= 'string' then return false end end; return n == #d" ) );
	EXPECT_TRUE( yes( "local l = vfs.list( 'data://configs/', 'json' ); if #l == 0 then return false end; local n = 0; for k, v in pairs( l ) do n = n + 1; if type( k ) ~= 'number' or type( v ) ~= 'string' then return false end end; return n == #l" ) );
})
#endif
