#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/math/transform.h>

namespace binds {
	void move( pod::Transform<>& self, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() == 1 ) {
			pod::Vector3f delta = *it++;
			self = limen::transform::move( self, delta );
		} else if ( va.size() == 2 ) {
			pod::Vector3f axis = *it++;
			double delta = *it++;
			self = limen::transform::move( self, axis, delta );
		}
	}
	void rotate( pod::Transform<>& self, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() == 1 ) {
			pod::Quaternion<> delta = *it++;
			self = limen::transform::rotate( self, delta );
		} else if ( va.size() == 2 ) {
			pod::Vector3f axis = *it++;
			double delta = *it++;
			self = limen::transform::rotate( self, axis, delta );
		}
	}
	pod::Transform<> flatten( const pod::Transform<>& t ) {
		return limen::transform::flatten( t );
	}
	pod::Axes axes( const pod::Transform<>& t, sol::optional<pod::Vector3f> at ) {
		return limen::transform::axes( t, at.value_or(pod::Vector3f{}) );
	}
	pod::Transform<> getReference( pod::Transform<>& t ) {
		return t.reference ? *t.reference : t;
	}
	void setReference( pod::Transform<>& self, pod::Transform<>& t ) {
		self.reference = &t;
	}
	void unreference( pod::Transform<>& self ) {
		self.reference = NULL;
	}
	pod::Transform<> lookAt( const pod::Transform<>& t, pod::Vector3f& at ) {
		auto transform = t;
		return limen::transform::lookAt( transform, at );
	}
	pod::Matrix4f model( const pod::Transform<>& t ) {
		return limen::transform::model( t );
	}

	pod::Transform<> fromMatrix( const pod::Matrix4f& matrix ) {
		return limen::transform::fromMatrix( matrix );
	}
	pod::Transform<>& reference( pod::Transform<>& transform, const pod::Transform<>& parent, sol::optional<bool> reorient ) {
		return limen::transform::reference( transform, parent, reorient.value_or(true) );
	}
	pod::Transform<> interpolate( const pod::Transform<>& from, const pod::Transform<>& to, float factor ) {
		return limen::transform::interpolate( from, to, factor );
	}
	pod::Transform<> inverse(const pod::Transform<>& t) {
		return limen::transform::inverse( t );
	}
	pod::Vector3f apply( const pod::Transform<>& transform, const pod::Vector3f& point ) {
		return limen::transform::apply( transform, point );
	}
	pod::Vector3f applyInverse(const pod::Transform<>& t, const pod::Vector3f& worldPoint) {
		return limen::transform::applyInverse( t, worldPoint );
	}
	pod::Transform<> relative(const pod::Transform<>& a, const pod::Transform<>& b) {
		return limen::transform::relative( a, b );
	}
}

namespace binds {
	pod::Axes axesZero() { return {}; }
	pod::Axes axesCopy( const pod::Axes& a ) { return a; }
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(pod::Axes)
LIMEN_LUA_REGISTER_COMPONENT(pod::Transform<>)

// bound by the Lua C API (native.h), as Sol had them: Transform has no constructor but `new` (Sol's own default)
namespace {
	using namespace ext::lua::native;
	static limen::StaticInitialization nativeTransform( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<pod::Axes>( L, "Axes" )
				.field<&pod::Axes::right>( "right" ).field<&pod::Axes::up>( "up" ).field<&pod::Axes::forward>( "forward" )
				.global( "Axes", &construct<&binds::axesZero, &binds::axesCopy> )
				.done();
			Class<pod::Transform<>>( L, "Transform" )
				.field<&pod::Transform<>::position>( "position" )
				.field<&pod::Transform<>::orientation>( "orientation" )
				.field<&pod::Transform<>::scale>( "scale" )
				.method<&binds::move>( "move" )
				.method<&binds::rotate>( "rotate" )
				.method<&binds::flatten>( "flatten" )
				.method<&binds::axes>( "axes" )
				.method<&binds::getReference>( "getReference" )
				.method<&binds::setReference>( "setReference" )
				.method<&binds::unreference>( "unreference" )
				.method<&binds::lookAt>( "lookAt" )
				.method<&binds::model>( "model" )
				.method<&binds::fromMatrix>( "fromMatrix" )
				.method<&binds::reference>( "reference" )
				.method<&binds::interpolate>( "interpolate" )
				.method<&binds::inverse>( "inverse" )
				.method<&binds::apply>( "apply" )
				.method<&binds::applyInverse>( "applyInverse" )
				.method<&binds::relative>( "relative" )
				.method<&make<pod::Transform<>>>( "new" )
				.global( "Transform" )
				.done();
		} );
	} );
}
#endif
