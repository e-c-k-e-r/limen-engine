#include <uf/engine/object/behaviors/lua.h>
#include <uf/engine/description/description.h>

#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/ext/lua/lua.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/singletons/pre_main.h>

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
			key = uf::profile::intern( uf::stl::string( ( std::string( "lua: " ) + info.short_src + ":" + std::to_string( info.linedefined ) ).c_str() ) );
			uf::profile::behaviorName( key, (const char*) key );
		} else lua_pop( L, 1 );
		keys[closure] = key;
		return key;
	}
	// what a closure asks for when it returns: -1 call again next tick, `false` sleep until woken, a number above 0 sleep that many seconds
	double call( uf::Object& self, const LUA_FUN& script ) {
		uint64_t start = 0; const void* key = NULL;
		if ( uf::profile::enabled ) { key = profileKey( script ); start = uf::profile::now(); }
		auto result = script(self);
		if ( start ) uf::profile::behavior( key, uf::profile::now() - start );
		if ( !result.valid() ) {
			sol::error err = result;
			UF_MSG_ERROR("{}", err.what());
			return -1.0;
		}
		if ( result.return_count() == 0 ) return -1.0;
		if ( result.get_type() == sol::type::boolean ) return result.get<bool>() ? -1.0 : 0.0;
		if ( result.get_type() == sol::type::number ) { double seconds = result.get<double>(); return seconds > 0.0 ? seconds : -1.0; }
		return -1.0;
	}
	void invoke( uf::Object& self, const uf::stl::vector<LUA_FUN>& functions ) {
		for ( auto& script : functions ) call( self, script );
	}
	// run tick closures minus sleepers, token read first so a wake during the tick is not missed
	void invokeTicks( uf::Object& self, uf::LuaBehavior::Metadata& metadata ) {
		const uint32_t token = self.wakeToken();
		auto& functions = metadata.tick;
		bool allAsleep = !functions.empty();
		for ( size_t i = 0; i < functions.size(); ++i ) {
			uf::LuaBehavior::Metadata::TickOptions* options = i < metadata.tickOptions.size() ? &metadata.tickOptions[i] : NULL;
			if ( options && options->sleeps && options->sleptAt == token ) continue; // asleep
			const double asked = call( self, functions[i] );
			if ( options && options->sleeps && asked >= 0.0 ) {
				options->sleptAt = token;
				if ( asked > 0.0 ) self.wakeAt( uf::physics::time::current + asked );
			} else allAsleep = false;
		}
		// every one asleep: the scene doesn't call LuaBehavior::tick until the entity is woken (uf::scene::registerSleeper)
		if ( allAsleep ) self.sleepAt( uf::scene::SLEEP_LUA, token ); else self.stayAwake( uf::scene::SLEEP_LUA );
	}
}

UF_BEHAVIOR_REGISTER_CPP(uf::LuaBehavior)
static uf::StaticInitialization LuaBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::LuaBehavior::tick, uf::scene::SLEEP_LUA ); } ); // asleep when every tick closure is
UF_BEHAVIOR_TRAITS_CPP(uf::LuaBehavior, ticks = false, renders = false, thread = "")
#define this (&self)
void uf::LuaBehavior::initialize( uf::Object& self ) {	
#if UF_USE_LUA
	if ( !ext::lua::enabled ) return;
	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::LUA ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );

		auto& loaded = uf::asset::get<ext::lua::Script>( payload.filename );
		if ( !loaded.env.valid() ) ext::lua::script( loaded.file, loaded );
		auto script = loaded;
		++this->getComponent<uf::LuaBehavior::Metadata>().scripts;
		script.env["ent"] = &this->as<uf::Object>();
		uf::description::Making making; // what its first run makes is its entity's, made again with it
		ext::lua::run( script );
	/*
		// crashes when trying to destroy the moved component (despite it having no reason to get destroyed)
		auto& script = payload.asComponent ? this->getComponent<ext::lua::Script>() : uf::asset::get<ext::lua::Script>( payload );
		if ( !payload.asComponent ) {
			auto userdata = uf::asset::release( payload.filename );
			this->moveComponent<ext::lua::Script>( userdata );
		}

		script.env["ent"] = &this->as<uf::Object>();
		ext::lua::run( script );
	*/
	});

	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.initialize );
#endif
}
void uf::LuaBehavior::destroy( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.destroy );
}
void uf::LuaBehavior::tick( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invokeTicks( self, metadata );
}
void uf::LuaBehavior::render( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.tick );
}
#undef this