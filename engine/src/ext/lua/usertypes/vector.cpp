#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/io/fmt.h>
#include <cmath>

namespace {
	// I don't remember specifically why beyond having the name drop the <> despite it getting culled anyways in last_ns or whatever
	typedef pod::Quaternion<> Quaternion;
}

namespace binds {
	// a pair (a look's turn, a stick): x and y, made from none, a copy or both, added, taken and scaled
	namespace v2f {
		pod::Vector2f zero() { return {}; }
		pod::Vector2f copy( const pod::Vector2f& v ) { return v; }
		pod::Vector2f xy( float x, float y ) { return { x, y }; }
		pod::Vector2f add( const pod::Vector2f& a, const pod::Vector2f& b ) { return { a.x + b.x, a.y + b.y }; }
		pod::Vector2f sub( const pod::Vector2f& a, const pod::Vector2f& b ) { return { a.x - b.x, a.y - b.y }; }
		pod::Vector2f mulS( const pod::Vector2f& a, float s ) { return { a.x * s, a.y * s }; }
		float norm( const pod::Vector2f& a ) { return std::sqrt( a.x * a.x + a.y * a.y ); }
		limen::stl::string toString( const pod::Vector2f& a ) { return FMT_FORMAT( "Vector2f({}, {})", a.x, a.y ); }
	}
	namespace v3f {
		pod::Vector3f zero() { return {}; }
		pod::Vector3f copy( const pod::Vector3f& v ) { return v; }
		pod::Vector3f xyz( float x, float y, float z ) { return limen::vector::create( x, y, z ); }
		float index( const pod::Vector3f& self, size_t index ) {
			return self[index];
		}
		float distance( pod::Vector3f& self, const pod::Vector3f& other ) {
			return limen::vector::distance( self, other );
		}
		pod::Vector3f add( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::add( left, right );
		}
		pod::Vector3f sub( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::subtract( left, right );
		}
		pod::Vector3f mul( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::multiply( left, right );
		}
		pod::Vector3f div( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::divide( left, right );
		}
		pod::Vector3f mulS( const pod::Vector3f& left, float right ) {
			return limen::vector::multiply( left, right );
		}
		pod::Vector3f divS( const pod::Vector3f& left, float right ) {
			return limen::vector::divide( left, right );
		}
		pod::Vector3f lerp( const pod::Vector3f& start, const pod::Vector3f& end, double delta ) {
			return limen::vector::lerp( start, end, delta );
		}
		pod::Vector3f normalize( const pod::Vector3f& self ) {
			return limen::vector::normalize( self );
		}
		float signedAngle( const pod::Vector3f& left, const pod::Vector3f& right, const pod::Vector3f& axis ) {
			return limen::vector::signedAngle( left, right, axis );
		}
		pod::Vector3f cross( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::cross( left, right );
		}
		float magnitude( const pod::Vector3f& self ) {
			return limen::vector::magnitude( self );
		}
		float norm( const pod::Vector3f& self ) {
			return limen::vector::norm( self );
		}
		float dot( const pod::Vector3f& left, const pod::Vector3f& right ) {
			return limen::vector::dot( left, right );
		}
		limen::stl::string toString( pod::Vector3f& self ) {
			return limen::string::toString( self );
		}
	}
	namespace v4f {
		pod::Vector4f zero() { return {}; }
		pod::Vector4f copy( const pod::Vector4f& v ) { return v; }
		pod::Vector4f xyzw( float x, float y, float z, float w ) { return limen::vector::create( x, y, z, w ); }
		float index( const pod::Vector4f& self, size_t index ) {
			return self[index];
		}
		float distance( pod::Vector4f& self, const pod::Vector4f& other ) {
			return limen::vector::distance( self, other );
		}
		pod::Vector4f add( const pod::Vector4f& left, const pod::Vector4f& right ) {
			return limen::vector::add( left, right );
		}
		pod::Vector4f sub( const pod::Vector4f& left, const pod::Vector4f& right ) {
			return limen::vector::subtract( left, right );
		}
		pod::Vector4f mul( const pod::Vector4f& left, const pod::Vector4f& right ) {
			return limen::vector::multiply( left, right );
		}
		pod::Vector4f div( const pod::Vector4f& left, const pod::Vector4f& right ) {
			return limen::vector::divide( left, right );
		}
		pod::Vector4f mulS( const pod::Vector4f& left, float right ) {
			return limen::vector::multiply( left, right );
		}
		pod::Vector4f divS( const pod::Vector4f& left, float right ) {
			return limen::vector::divide( left, right );
		}
		pod::Vector4f lerp( const pod::Vector4f& start, const pod::Vector4f& end, double delta ) {
			return limen::vector::lerp( start, end, delta );
		}
		pod::Vector4f normalize( const pod::Vector4f& self ) {
			return limen::vector::normalize( self );
		}
		float magnitude( const pod::Vector4f& self ) {
			return limen::vector::magnitude( self );
		}
		float norm( const pod::Vector4f& self ) {
			return limen::vector::norm( self );
		}
		float dot( const pod::Vector4f& left, const pod::Vector4f& right ) {
			return limen::vector::dot( left, right );
		}
		limen::stl::string toString( pod::Vector4f& self ) {
			return limen::string::toString( self );
		}
	}
}

namespace binds {
	::Quaternion identity() { return { 0, 0, 0, 1 }; }
	float index( const ::Quaternion& self, size_t index ) {
		return self[index];
	}
	::Quaternion lookAt( const pod::Vector3f& at, const pod::Vector3f& up ) {
		return limen::quaternion::lookAt( at, up );
	}
	::Quaternion normalize( const ::Quaternion& self ) {
		return limen::quaternion::normalize( self );
	}
	::Quaternion multiply( const ::Quaternion& left, const ::Quaternion& right ) {
		return limen::quaternion::multiply( left, right );
	}
	::Quaternion axisAngle( sol::object arg, float angle ){
		if ( arg.is<pod::Vector3f>() ) {
			return limen::quaternion::axisAngle( arg.as<pod::Vector3f>(), angle );
		} else if ( arg.is<sol::table>() ) {
			sol::table table = arg.as<sol::table>();
			return limen::quaternion::axisAngle( pod::Vector3f{ (float) table[1], table[2], table[3] }, angle ); // (a Lua list is from 1)
		}
		return ::Quaternion{};
	}
	pod::Vector3f rotate( const ::Quaternion& left, const pod::Vector3f& right ) {
		return limen::quaternion::rotate( left, right );
	}
	::Quaternion euler( float pitch, float yaw, float roll ) {
		return limen::quaternion::euler( pitch, yaw, roll );
	}
	::Quaternion conjugate( const ::Quaternion& quaternion ) {
		return limen::quaternion::conjugate( quaternion );
	}
	::Quaternion inverse( const ::Quaternion& quaternion ) {
		return limen::quaternion::inverse( quaternion );
	}
	float pitch( const ::Quaternion& quaternion ) {
		return limen::quaternion::pitch( quaternion );
	}
	float yaw( const ::Quaternion& quaternion ) {
		return limen::quaternion::yaw( quaternion );
	}
	float roll( const ::Quaternion& quaternion ) {
		return limen::quaternion::roll( quaternion );
	}
	::Quaternion slerp( const ::Quaternion& left, const ::Quaternion& right, float a ) {
		return limen::quaternion::slerp( left, right, a );
	}
	pod::Matrix4f matrix( const ::Quaternion& q ) {
		return limen::quaternion::matrix( q );
	}
	limen::stl::string __tostring( const ::Quaternion& self ) {
		return limen::string::toString( self );
	}
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(pod::Vector2f)
LIMEN_LUA_REGISTER_COMPONENT(pod::Vector3f)
LIMEN_LUA_REGISTER_COMPONENT(pod::Vector4f)
LIMEN_LUA_REGISTER_COMPONENT(::Quaternion)

// bound by the Lua C API (native.h), as Sol had them
namespace {
	using namespace ext::lua::native;
	static limen::init::Registration nativeVectors( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<pod::Vector2f>( L, "Vector2f" )
				.field<&pod::Vector2f::x>( "x" ).field<&pod::Vector2f::y>( "y" )
				.method<&binds::v2f::norm>( "norm" )
				.meta( "__add", &bind<&binds::v2f::add> )
				.meta( "__sub", &bind<&binds::v2f::sub> )
				.meta( "__mul", &bind<&binds::v2f::mulS> )
				.meta( "__tostring", &bind<&binds::v2f::toString> )
				.global( "Vector2f", &construct<&binds::v2f::zero, &binds::v2f::copy, &binds::v2f::xy> )
				.done();
			Class<pod::Vector3f>( L, "Vector3f" )
				.field<&pod::Vector3f::x>( "x" ).field<&pod::Vector3f::y>( "y" ).field<&pod::Vector3f::z>( "z" )
				.method<&binds::v3f::index>( "v" )
				.method<&binds::v3f::distance>( "distance" )
				.method<&binds::v3f::lerp>( "lerp" )
				.method<&binds::v3f::normalize>( "normalize" )
				.method<&binds::v3f::cross>( "cross" )
				.method<&binds::v3f::signedAngle>( "signedAngle" )
				.method<&binds::v3f::magnitude>( "magnitude" )
				.method<&binds::v3f::norm>( "norm" )
				.method<&binds::v3f::dot>( "dot" )
				.meta( "__add", &bind<&binds::v3f::add> )
				.meta( "__sub", &bind<&binds::v3f::sub> )
				.meta( "__mul", &overload<&binds::v3f::mul, &binds::v3f::mulS> ) // (Sol kept only the second of the two: v * v never worked)
				.meta( "__div", &overload<&binds::v3f::div, &binds::v3f::divS> )
				.meta( "__tostring", &bind<&binds::v3f::toString> )
				.global( "Vector3f", &construct<&binds::v3f::zero, &binds::v3f::copy, &binds::v3f::xyz> )
				.done();
			// Vector4f and Quaternion are one C++ type, so one metatable: under Sol the later (Quaternion) won, and a Vector4f
			// had only the quaternion's methods; here it has both (* is the quaternion product, or a scale)
			Class<pod::Vector4f>( L, "Quaternion" )
				.field<&pod::Vector4f::x>( "x" ).field<&pod::Vector4f::y>( "y" ).field<&pod::Vector4f::z>( "z" ).field<&pod::Vector4f::w>( "w" )
				.method<&binds::index>( "v" )
				.method<&binds::lookAt>( "lookAt" )
				.method<&binds::normalize>( "normalize" )
				.method<&binds::multiply>( "multiply" )
				.method<&binds::axisAngle>( "axisAngle" )
				.method<&binds::rotate>( "rotate" )
				.method<&binds::euler>( "euler" )
				.method<&binds::conjugate>( "conjugate" )
				.method<&binds::inverse>( "inverse" )
				.method<&binds::pitch>( "pitch" )
				.method<&binds::yaw>( "yaw" )
				.method<&binds::roll>( "roll" )
				.method<&binds::slerp>( "slerp" )
				.method<&binds::matrix>( "matrix" )
				.method<&binds::v4f::distance>( "distance" )
				.method<&binds::v4f::lerp>( "lerp" )
				.method<&binds::v4f::magnitude>( "magnitude" )
				.method<&binds::v4f::norm>( "norm" )
				.method<&binds::v4f::dot>( "dot" )
				.meta( "__add", &bind<&binds::v4f::add> )
				.meta( "__sub", &bind<&binds::v4f::sub> )
				.meta( "__mul", &overload<&binds::multiply, &binds::v4f::mulS> )
				.meta( "__div", &overload<&binds::v4f::div, &binds::v4f::divS> )
				.meta( "__tostring", &bind<&binds::__tostring> )
				.global( "Quaternion", &construct<&binds::identity, &binds::v4f::copy, &binds::v4f::xyzw> )
				.global( "Vector4f", &construct<&binds::v4f::zero, &binds::v4f::copy, &binds::v4f::xyzw> )
				.done();
		} );
	} );
}
#endif
