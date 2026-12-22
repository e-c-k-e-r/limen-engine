#pragma once

#include <limen/config.h>

#include <sstream>
#include <limen/utils/memory/vector.h>
#include <cmath>
#include <stdint.h>

#include <limen/utils/math/angle.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/matrix.h>

#include "math.h"
namespace pod {
	// Simple quaterions (designed [to store in arrays] with minimal headaches)
	template<typename T = NUM> using Quaternion = Vector4t<T>;
}

namespace limen {
	namespace quaternion {
		template<typename T = NUM> /*FORCE_INLINE*/ pod::Quaternion<T> /*LIMEN_API*/ identity();
		template<typename T> /*FORCE_INLINE*/ T /*LIMEN_API*/ multiply( const T& left, const T& right );
		template<typename T> /*FORCE_INLINE*/ pod::Vector3t<T> /*LIMEN_API*/ rotate( const pod::Quaternion<T>& left, const pod::Vector3t<T>& right );
		template<typename T> /*FORCE_INLINE*/ pod::Vector4t<T> /*LIMEN_API*/ rotate( const pod::Quaternion<T>& left, const pod::Vector4t<T>& right );
		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ sum( const T& vector );
		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ product( const T& vector );


		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ dot( const T& left, const T& right );
		template<typename T> /*FORCE_INLINE*/ pod::Angle /*LIMEN_API*/ angle( const T& a, const T& b );

		template<typename T> /*FORCE_INLINE*/ T /*LIMEN_API*/ lerp( const T& from, const T& to, typename T::type_t delta );
		template<typename T> /*FORCE_INLINE*/ T /*LIMEN_API*/ slerp( const T& from, const T& to, typename T::type_t delta );
		template<typename T> /*FORCE_INLINE*/ T /*LIMEN_API*/ nlerp( const T& from, const T& to, typename T::type_t delta ); // the shorter way (to or -to), normalized

		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ distanceSquared( const T& a, const T& b );
		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ distance( const T& a, const T& b );
		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ magnitude( const T& vector );
		template<typename T> /*FORCE_INLINE*/ typename T::type_t /*LIMEN_API*/ norm( const T& vector );
		template<typename T> /*FORCE_INLINE*/ T /*LIMEN_API*/ normalize( const T& vector ); // (none: no turn)

		template<typename T> /*FORCE_INLINE*/ pod::Matrix4t<T> matrix( const pod::Quaternion<T>& quaternion );
		template<typename T> /*FORCE_INLINE*/ pod::Matrix3t<T> matrix3( const pod::Quaternion<T>& quaternion );
		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> axisAngle( const pod::Vector3t<T>& axis, T angle );
		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> unitVectors( const pod::Vector3t<T>& u, const pod::Vector3t<T>& v );
		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> lookAt( const pod::Vector3t<T>& source, const pod::Vector3t<T>& destination );
		
		template<typename T> /*FORCE_INLINE*/ T conjugate( const T& quaternion );
		template<typename T> /*FORCE_INLINE*/ T inverse( const T& quaternion );

		template<typename T> /*FORCE_INLINE*/ T& /*LIMEN_API*/ multiply_( T& left, const T& right );
		template<typename T> /*FORCE_INLINE*/ T& /*LIMEN_API*/ normalize_( T& vector );
		template<typename T> /*FORCE_INLINE*/ T& conjugate_( T& quaternion );
		template<typename T> /*FORCE_INLINE*/ T& inverse_( T& quaternion );

		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> euler( T pitch, T yaw, T roll );
		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> euler( const pod::Vector3t<T>& angles );
		template<typename T> /*FORCE_INLINE*/ pod::Vector3t<T> euler( const pod::Quaternion<T>& quaternion );

		template<typename T> /*FORCE_INLINE*/ T pitch( const pod::Quaternion<T>& quaternion );
		template<typename T> /*FORCE_INLINE*/ T yaw( const pod::Quaternion<T>& quaternion );
		template<typename T> /*FORCE_INLINE*/ T roll( const pod::Quaternion<T>& quaternion );
		
		template<typename T> /*FORCE_INLINE*/ pod::Quaternion<T> fromMatrix( const pod::Matrix4t<T>& matrix );
	}
}

#include "quaternion/quaternion.inl"