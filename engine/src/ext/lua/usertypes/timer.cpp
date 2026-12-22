#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/math/physics.h>

namespace binds {
	double elapsed( pod::Timer<>& self ) { return self.elapsed().asDouble(); }
	void start( pod::Timer<>& self ) { return self.start(); }
	void stop( pod::Timer<>& self ) { return self.stop(); }
	void reset( pod::Timer<>& self ) { return self.reset(); }
	void update( pod::Timer<>& self ) { return self.update(); }
	bool running( pod::Timer<>& self ) { return self.running(); }
}

namespace binds {
	// (Timer::start's argument has a default Lua cannot see: start() was an error under Sol, which the valve scripts call)
	void startNow( pod::Timer<>& self ) { self.start(); }
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(pod::Timer<>)

// bound by the Lua C API (native.h), as Sol had it: no constructor but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static limen::StaticInitialization nativeTimer( []{
		ext::lua::onInitialization( []{
			Class<pod::Timer<>>( ext::lua::state.lua_state(), "Timer" )
				.method<&binds::elapsed>( "elapsed" )
				.method<&binds::startNow>( "start" )
				.method<&binds::stop>( "stop" )
				.method<&binds::reset>( "reset" )
				.method<&binds::update>( "update" )
				.method<&binds::running>( "running" )
				.method<&make<pod::Timer<>>>( "new" )
				.global( "Timer" )
				.done();
		} );
	} );
}
#endif
