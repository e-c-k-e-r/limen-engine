#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/math/matrix.h>

namespace binds {
	float index( const pod::Matrix4f& self, const size_t& index ) {
		return self[index];
	}
	pod::Matrix4f translate( const pod::Matrix4f& self, const pod::Vector3f& v ) {
		return limen::matrix::translate( self, v );
	}
	pod::Matrix4f scale( const pod::Matrix4f& self, const pod::Vector3f& v ) {
		return limen::matrix::scale( self, v );
	}
	pod::Matrix4f multiply( const pod::Matrix4f& left, const pod::Matrix4f& right ) {
		return limen::matrix::multiply( left, right );
	}
	pod::Matrix4f inverse( const pod::Matrix4f& m ) {
		return limen::matrix::inverse( m );
	}
	pod::Matrix4f identity( const pod::Matrix4f& ) {
		return limen::matrix::identity();
	}
}

namespace binds {
	pod::Matrix4f identityMatrix() { return limen::matrix::identity(); }
	pod::Matrix4f copy( const pod::Matrix4f& m ) { return m; }
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(pod::Matrix4f)

// bound by the Lua C API (native.h), as Sol had it
namespace {
	using namespace ext::lua::native;
	static limen::StaticInitialization nativeMatrix( []{
		ext::lua::onInitialization( []{
			Class<pod::Matrix4f>( ext::lua::state.lua_state(), "Matrix4f" )
				.method<&binds::index>( "m" )
				.method<&binds::multiply>( "multiply" )
				.method<&binds::inverse>( "inverse" )
				.method<&binds::translate>( "translate" )
				.method<&binds::scale>( "scale" )
				.method<&binds::identityMatrix>( "identity" )
				.meta( "__mul", &bind<&binds::multiply> )
				.global( "Matrix4f", &construct<&binds::identityMatrix, &binds::copy> )
				.done();
		} );
	} );
}
#endif
