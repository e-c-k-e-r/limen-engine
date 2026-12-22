#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/camera/camera.h>
#include <algorithm>

namespace binds {
	pod::Matrix4f viewGet( const pod::Camera& self ) { return limen::camera::view( self ); }
	pod::Matrix4f viewAt( const pod::Camera& self, int at ) { return limen::camera::view( self, (size_t) std::max( 0, at ) ); }
	void viewSetAll( pod::Camera& self, const pod::Matrix4f& matrix ) { limen::camera::view( self, matrix ); }
	void viewSetAt( pod::Camera& self, const pod::Matrix4f& matrix, int at ) { limen::camera::view( self, matrix, at ); }
	pod::Matrix4f projectionGet( const pod::Camera& self ) { return limen::camera::projection( self ); }
	pod::Matrix4f projectionAt( const pod::Camera& self, int at ) { return limen::camera::projection( self, (size_t) std::max( 0, at ) ); }
	void projectionSetAll( pod::Camera& self, const pod::Matrix4f& matrix ) { limen::camera::projection( self, matrix ); }
	void projectionSetAt( pod::Camera& self, const pod::Matrix4f& matrix, int at ) { limen::camera::projection( self, matrix, at ); }
	pod::Vector3f eye( const pod::Camera& self ) { return limen::camera::eye( self ); }
	pod::Vector3f eyeAt( const pod::Camera& self, int at ) { return limen::camera::eye( self, at ); }
	void update( pod::Camera& self ) { limen::camera::update( self ); }
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(pod::Camera)

// bound by the Lua C API (native.h): a pod's fields and the camera's free functions
namespace {
	using namespace ext::lua::native;
	static limen::StaticInitialization nativeCamera( []{
		ext::lua::onInitialization( []{
			Class<pod::Camera>( ext::lua::state.lua_state(), "Camera" )
				.field<&pod::Camera::transform>( "transform" )
				.field<&pod::Camera::views>( "views" )
				.field<&pod::Camera::stereoscopic>( "stereoscopic" )
				.method<&binds::viewGet, &binds::viewAt, &binds::viewSetAll, &binds::viewSetAt>( "view" )
				.method<&binds::projectionGet, &binds::projectionAt, &binds::projectionSetAll, &binds::projectionSetAt>( "projection" )
				.method<&binds::eye, &binds::eyeAt>( "eye" )
				.method<&binds::update>( "update" )
				.method<&make<pod::Camera>>( "new" )
				.global( "Camera" )
				.done();
		} );
	} );
}
#endif
