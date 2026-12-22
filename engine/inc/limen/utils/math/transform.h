#pragma once

#include <limen/config.h>

#include <sstream>
#include <limen/utils/memory/vector.h>
#include <cmath>
#include <stdint.h>

#include <limen/utils/math/angle.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/time/time.h>
#include "math.h"
namespace pod {
	// Simple transforms (designed [to store in arrays] with minimal headaches)
	template<typename T = pod::Math::num_t>
	struct /*LIMEN_API*/ Transform {
		typedef T type_t;

		alignas(16) pod::Vector3t<T> position = {0, 0, 0 };
		alignas(16) pod::Quaternion<T> orientation = {0, 0, 0, 1};
		alignas(16) pod::Vector3t<T> scale = {1, 1, 1};		

		pod::Transform<T>* reference = NULL;
	};

	struct Axes {
		pod::Vector3f right = { 1, 0, 0 };
		pod::Vector3f up = { 0, 1, 0 };
		pod::Vector3f forward = { 0, 0, 1 };
	};
}

namespace limen {
	namespace transform {
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ initialize( pod::Transform<T>& transform );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ initialize();
		template<typename T> pod::Axes /*LIMEN_API*/ axes( const pod::Transform<T>& transform, const pod::Vector3t<T>& at = {} );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ lookAt( pod::Transform<T>& transform, const pod::Vector3t<T>& at );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ move( pod::Transform<T>& transform, const pod::Vector3t<T>& axis, pod::Math::num_t delta );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ move( pod::Transform<T>& transform, const pod::Vector3t<T>& delta );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ rotate( pod::Transform<T>& transform, const pod::Vector3t<T>& axis, pod::Math::num_t delta );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ rotate( pod::Transform<T>& transform, const pod::Quaternion<T>& quat );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ scale( pod::Transform<T>& transform, const pod::Vector3t<T>& factor );
		template<typename T> inline pod::Transform<T> /*LIMEN_API*/ condense( const pod::Transform<T>& transform );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ flatten( const pod::Transform<T>& transform, size_t depth = SIZE_MAX );
		template<typename T> pod::Matrix4t<T> /*LIMEN_API*/ model( const pod::Transform<T>& transform, bool flatten = false, size_t depth = SIZE_MAX );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ fromMatrix( const pod::Matrix4t<T>& matrix );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ reference( pod::Transform<T>& transform, const pod::Transform<T>& parent, bool reorient = true );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ interpolate( const pod::Transform<T>& from, const pod::Transform<T>& to, float factor );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ inverse(const pod::Transform<T>& t);
		// forced inline because of a GCC quirk
		template<typename T> pod::Vector3t<T> FORCE_INLINE /*LIMEN_API*/ apply( const pod::Transform<T>& transform, const pod::Vector3t<T>& point );
		template<typename T> pod::Vector3t<T> FORCE_INLINE /*LIMEN_API*/ applyInverse(const pod::Transform<T>& t, const pod::Vector3t<T>& worldPoint);
		template<typename T> pod::Transform<T> /*LIMEN_API*/ relative(const pod::Transform<T>& a, const pod::Transform<T>& b);

		template<typename T> limen::stl::string /*LIMEN_API*/ toString( const pod::Transform<T>&, bool flatten = true );
		template<typename T> ext::json::Value /*LIMEN_API*/ encode( const pod::Transform<T>&, bool flatten = true, const ext::json::EncodingSettings& = {} );
		template<typename T> pod::Transform<T>& /*LIMEN_API*/ decode( const ext::json::Value&, pod::Transform<T>& );
		template<typename T> pod::Transform<T> /*LIMEN_API*/ decode( const ext::json::Value&, const pod::Transform<T>& = {} );
	}
}

#include <sstream>
namespace limen {
	namespace string {
		template<typename T>
		limen::stl::string toString( const pod::Transform<T>& v, bool flatten = true );
	}
}
namespace ext {
	namespace json {
		template<typename T>
		ext::json::Value encode( const pod::Transform<T>& v, bool flatten = false );
		template<typename T>
		pod::Transform<T> decode( const ext::json::Value& v );
	}
}

#include "transform/transform.inl"