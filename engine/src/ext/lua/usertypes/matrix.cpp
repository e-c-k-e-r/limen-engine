#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/math/matrix.h>

namespace binds {
	float index( const pod::Matrix4f& self, const size_t& index ) {
		return self[index];
	}
	pod::Matrix4f translate( const pod::Matrix4f& self, const pod::Vector3f& v ) {
		return uf::matrix::translate( self, v );
	}
	pod::Matrix4f scale( const pod::Matrix4f& self, const pod::Vector3f& v ) {
		return uf::matrix::scale( self, v );
	}
	pod::Matrix4f multiply( const pod::Matrix4f& left, const pod::Matrix4f& right ) {
		return uf::matrix::multiply( left, right );
	}
	pod::Matrix4f inverse( const pod::Matrix4f& m ) {
		return uf::matrix::inverse( m );
	}
	pod::Matrix4f identity( const pod::Matrix4f& ) {
		return uf::matrix::identity();
	}
}

namespace binds {
	pod::Matrix4f identityMatrix() { return uf::matrix::identity(); }
	pod::Matrix4f copy( const pod::Matrix4f& m ) { return m; }
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(pod::Matrix4f)

// bound by the Lua C API (native.h), as Sol had it
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeMatrix( []{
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
