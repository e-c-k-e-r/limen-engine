#include <limen/engine/object/behaviors/lua.h>
#include <limen/engine/description/description.h>

#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/ext/lua/lua.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/singletons/pre_main.h>

namespace {
	// key of a Lua closure for `profile behaviors`: interned file:line, the same for every entity running it
	const void* profileKey( const LUA_FUN& script ) {
		static thread_local std::unordered_map<const void*, const void*> keys; // closure -> key
		lua_State* L = script.lua_state();
		script.push( L );
		const void* closure = lua_topointer( L, -1 );
		auto found = keys.find( closure );
		if ( found != keys.end() ) { lua_pop( L, 1 ); return found->second; }
		lua_Debug info;
		const void* key = closure;
		if ( lua_getinfo( L, ">S", &info ) ) { // pops the function
			key = limen::profile::intern( limen::stl::string( ( std::string( "lua: " ) + info.short_src + ":" + std::to_string( info.linedefined ) ).c_str() ) );
			limen::profile::behaviorName( key, (const char*) key );
		} else lua_pop( L, 1 );
		keys[closure] = key;
		return key;
	}
	// what a closure asks for when it returns: -1 call again next tick, `false` sleep until woken, a number above 0 sleep that many seconds
	double call( limen::Object& self, const LUA_FUN& script ) {
		uint64_t start = 0; const void* key = NULL;
		if ( limen::profile::enabled ) { key = profileKey( script ); start = limen::profile::now(); }
		auto result = script(self);
		if ( start ) limen::profile::behavior( key, limen::profile::now() - start );
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR("{}", err.what());
			return -1.0;
		}
		if ( result.return_count() == 0 ) return -1.0;
		if ( result.get_type() == sol::type::boolean ) return result.get<bool>() ? -1.0 : 0.0;
		if ( result.get_type() == sol::type::number ) { double seconds = result.get<double>(); return seconds > 0.0 ? seconds : -1.0; }
		return -1.0;
	}
	void invoke( limen::Object& self, const limen::stl::vector<LUA_FUN>& functions ) {
		for ( auto& script : functions ) call( self, script );
	}
	// run tick closures minus sleepers, token read first so a wake during the tick is not missed
	void invokeTicks( limen::Object& self, limen::LuaBehavior::State& metadata ) {
		const uint32_t token = self.wakeToken();
		auto& functions = metadata.tick;
		bool allAsleep = !functions.empty();
		for ( size_t i = 0; i < functions.size(); ++i ) {
			limen::LuaBehavior::State::TickOptions* options = i < metadata.tickOptions.size() ? &metadata.tickOptions[i] : NULL;
			if ( options && options->sleeps && options->sleptAt == token ) continue; // asleep
			const double asked = call( self, functions[i] );
			if ( options && options->sleeps && asked >= 0.0 ) {
				options->sleptAt = token;
				if ( asked > 0.0 ) self.wakeAt( limen::physics::time::current + asked );
			} else allAsleep = false;
		}
		// every one asleep: the scene doesn't call LuaBehavior::tick until the entity is woken (limen::scene::registerSleeper)
		if ( allAsleep ) self.sleepAt( limen::scene::SLEEP_LUA, token ); else self.stayAwake( limen::scene::SLEEP_LUA );
	}
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::LuaBehavior)
static limen::StaticInitialization LuaBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::LuaBehavior::tick, limen::scene::SLEEP_LUA ); } ); // asleep when every tick closure is
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LuaBehavior, ticks = false, renders = false, thread = "")
#define this (&self)
void limen::LuaBehavior::initialize( limen::Object& self ) {	
#if LIMEN_USE_LUA
	if ( !ext::lua::enabled ) return;
	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !limen::asset::isExpected( payload, limen::asset::Type::LUA ) ) return;
		if ( !limen::asset::has( payload ) ) limen::asset::load( payload );

		auto& loaded = limen::asset::get<ext::lua::Script>( payload.filename );
		if ( !loaded.env.valid() ) ext::lua::script( loaded.file, loaded );
		auto script = loaded;
		++this->getComponent<limen::LuaBehavior::State>().scripts;
		script.env["ent"] = &this->as<limen::Object>();
		limen::description::Making making; // what its first run makes is its entity's, made again with it
		ext::lua::run( script );
	/*
		// crashes when trying to destroy the moved component (despite it having no reason to get destroyed)
		auto& script = payload.asComponent ? this->getComponent<ext::lua::Script>() : limen::asset::get<ext::lua::Script>( payload );
		if ( !payload.asComponent ) {
			auto userdata = limen::asset::release( payload.filename );
			this->moveComponent<ext::lua::Script>( userdata );
		}

		script.env["ent"] = &this->as<limen::Object>();
		ext::lua::run( script );
	*/
	});

	auto& metadata = self.getComponent<limen::LuaBehavior::State>();
	::invoke( self, metadata.initialize );
#endif
}
void limen::LuaBehavior::destroy( limen::Object& self ) {
	auto& metadata = self.getComponent<limen::LuaBehavior::State>();
	::invoke( self, metadata.destroy );
}
void limen::LuaBehavior::tick( limen::Object& self ) {
	auto& metadata = self.getComponent<limen::LuaBehavior::State>();
	::invokeTicks( self, metadata );
}
void limen::LuaBehavior::render( limen::Object& self ) {
	auto& metadata = self.getComponent<limen::LuaBehavior::State>();
	::invoke( self, metadata.tick );
}
#undef this