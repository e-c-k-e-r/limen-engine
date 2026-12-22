#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/camera/camera.h>
#include <algorithm>

namespace binds {
	pod::Matrix4f viewGet( const pod::Camera& self ) { return uf::camera::view( self ); }
	pod::Matrix4f viewAt( const pod::Camera& self, int at ) { return uf::camera::view( self, (size_t) std::max( 0, at ) ); }
	void viewSetAll( pod::Camera& self, const pod::Matrix4f& matrix ) { uf::camera::view( self, matrix ); }
	void viewSetAt( pod::Camera& self, const pod::Matrix4f& matrix, int at ) { uf::camera::view( self, matrix, at ); }
	pod::Matrix4f projectionGet( const pod::Camera& self ) { return uf::camera::projection( self ); }
	pod::Matrix4f projectionAt( const pod::Camera& self, int at ) { return uf::camera::projection( self, (size_t) std::max( 0, at ) ); }
	void projectionSetAll( pod::Camera& self, const pod::Matrix4f& matrix ) { uf::camera::projection( self, matrix ); }
	void projectionSetAt( pod::Camera& self, const pod::Matrix4f& matrix, int at ) { uf::camera::projection( self, matrix, at ); }
	pod::Vector3f eye( const pod::Camera& self ) { return uf::camera::eye( self ); }
	pod::Vector3f eyeAt( const pod::Camera& self, int at ) { return uf::camera::eye( self, at ); }
	void update( pod::Camera& self ) { uf::camera::update( self ); }
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(pod::Camera)

// bound by the Lua C API (native.h): a pod's fields and the camera's free functions
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeCamera( []{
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
