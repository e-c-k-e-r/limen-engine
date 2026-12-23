template<typename T>
constexpr bool simd_able_v = std::is_same_v<T, float> || std::is_same_v<T, int32_t> || std::is_same_v<T, uint32_t>;
// SSE only for four lanes: a Vector2/3 is loaded into a padded register and stored back each op (slower than scalar), and its padding lane fails < and >
template<typename T>
constexpr bool simd_sse_v = simd_able_v<typename T::type_t> && T::size == 4;

// (forced inline: at the Dreamcast's -Os each component would be a call)
template<size_t N, typename F>
FORCE_INLINE constexpr void for_each_index(F&& f) {
	[&]<std::size_t... I>(std::index_sequence<I...>) __attribute__((always_inline)) {
		(f(std::integral_constant<std::size_t, I>{}), ...);
	}(std::make_index_sequence<N>{});
}

#if LIMEN_USE_SIMD
	#include "simd.h"
#endif

#define FOR_EACH( N, F ) for_each_index<N>([&](auto i) __attribute__((always_inline)) F )
#define FOR_EACH_( N, F ) for ( auto i = 0; i < N; ++i ) F;

template<typename T, typename Op>
T elementwise( const T& left, const T& right, Op&& op ) {
	T res;
	FOR_EACH(T::size, {
		res[i] = op(left[i], right[i]);
	});
	return res;
}

template<typename T>
pod::Vector1t<T> limen::vector::create( T x ) {
	return pod::Vector1t<T>{ x };
}
template<typename T>
pod::Vector2t<T> limen::vector::create( T x, T y ) {
	return pod::Vector2t<T>{ x, y };
}
template<typename T>
pod::Vector3t<T> limen::vector::create( T x, T y, T z ) {
	return pod::Vector3t<T>{ x, y, z };
}
template<typename T>
pod::Vector4t<T> limen::vector::create( T x, T y, T z, T w ) {
	return pod::Vector4t<T>{ x, y, z, w };
}
template<typename T, size_t N>
pod::Vector<T, N> limen::vector::copy( const pod::Vector<T, N>& v ) {
	return v;
}
template<typename T, size_t N>
pod::Vector<T, N> limen::vector::copy( const T* p ) {
	return *((pod::Vector<T, N>*) p);
}
template<typename T, size_t N, typename U>
FORCE_INLINE pod::Vector<T, N> limen::vector::cast( const U& from ) {
	pod::Vector<T, N> to = {};
	#pragma unroll // GCC unroll N
	for ( auto i = 0; i < N && i < U::size; ++i )
		to[i] = from[i];
	return to;
}
template<typename T, size_t N>
FORCE_INLINE pod::Vector<T, N> limen::vector::fill( const T v ) {
	pod::Vector<T, N> res;
	FOR_EACH(T::size, {
		res[i] = v;
	});
	return res;
}
template<typename T>
FORCE_INLINE bool limen::vector::equals( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::all( limen::simd::equals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] == right[i]) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::notEquals( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::any( limen::simd::notEquals( left, right ) );
	}
#endif
	bool result = false;
	FOR_EACH(T::size, {
		if ( left[i] != right[i] ) result = true;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::less( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::all( limen::simd::less( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] < right[i]) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::lessEquals( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::all( limen::simd::lessEquals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] <= right[i]) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::greater( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::all( limen::simd::greater( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] > right[i]) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::greaterEquals( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::all( limen::simd::greaterEquals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] >= right[i]) ) result = false;
	});
	return result;
}
//
template<typename T>
FORCE_INLINE bool limen::vector::equals( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::all( limen::simd::equals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] == right) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::notEquals( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::any( limen::simd::notEquals( left, right ) );
	}
#endif
	bool result = false;
	FOR_EACH(T::size, {
		if ( left[i] != right ) result = true;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::less( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::all( limen::simd::less( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] < right) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::lessEquals( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::all( limen::simd::lessEquals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] <= right) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::greater( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::all( limen::simd::greater( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] > right) ) result = false;
	});
	return result;
}
template<typename T>
FORCE_INLINE bool limen::vector::greaterEquals( const T& left, const typename T::type_t right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && T::size == 4 ) {
		return limen::simd::all( limen::simd::greaterEquals( left, right ) );
	}
#endif
	bool result = true;
	FOR_EACH(T::size, {
		if ( !(left[i] >= right) ) result = false;
	});
	return result;
}
//
template<typename T>
bool limen::vector::isValid( const T& v ) {
	if constexpr ( std::is_same_v<typename T::type_t, float> ) {
		bool result = true;
		FOR_EACH(T::size, {
			union { float f; uint32_t i; } pun;
			pun.f = v[i];

			if ( (pun.i & 0x7FFFFFFF) > 0x7F800000 ) {
				result = false;
			}
		});
		return result;
	}
	else if constexpr ( std::is_same_v<typename T::type_t, double> ) {
		bool result = true;
		FOR_EACH(T::size, {
			union { double d; uint64_t i; } pun;
			pun.d = v[i];

			if ( (pun.i & 0x7FFFFFFFFFFFFFFF) > 0x7FF0000000000000 ) {
				result = false;
			}
		});
		return result;
	}
	else {
		return true;
	}
}
template<typename T>
FORCE_INLINE T limen::vector::add( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add( left, right );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = left[i] + right[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::add( const T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add( vector, scalar );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = vector[i] + scalar;
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::add( typename T::type_t scalar, const T& vector ) {
	return limen::vector::add( vector, scalar );
}
template<typename T>
FORCE_INLINE T limen::vector::subtract( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::sub( left, right );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = left[i] - right[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::subtract( const T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::sub( vector, scalar );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = vector[i] - scalar;
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::subtract( typename T::type_t scalar, const T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::sub( scalar, vector );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = scalar - vector[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::multiply( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::mul( left, right );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = left[i] * right[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::multiply( const T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::mul( vector, scalar );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = vector[i] * scalar;
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::multiply( typename T::type_t scalar, const T& vector ) {
	return limen::vector::multiply( vector, scalar );
}
template<typename T>
FORCE_INLINE T limen::vector::divide( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::div( left, right );
	}
#elif LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T res;
		FOR_EACH(T::size, {
			res[i] = MATH_Fast_Divide( left[i], right[i] );
		});
		return res;
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = left[i] / right[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::divide( const T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::div( vector, scalar );
	}
#elif LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T res;
		FOR_EACH(T::size, {
			res[i] = MATH_Fast_Divide( vector[i], scalar );
		});
		return res;
	}
#endif
	T res;
	float recip = 1.0f / static_cast<float>(scalar);
	FOR_EACH(T::size, {
		res[i] = vector[i] * recip;
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::divide( typename T::type_t scalar, const T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::div( scalar, vector );
	}
#elif LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T res;
		FOR_EACH(T::size, {
			res[i] = MATH_Fast_Divide( scalar, vector[i] );
		});
		return res;
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = scalar / vector[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::sum( const T& vector ) {
	typename T::type_t res = 0;
	FOR_EACH(T::size, {
		res += vector[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::product( const T& vector ) {
	typename T::type_t res = 1;
	FOR_EACH(T::size, {
		res *= vector[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::negate( const T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::mul( vector, -1.f );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = -vector[i];
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::abs( const T& vector ) {
	T res;
	FOR_EACH(T::size, {
		res[i] = std::abs( vector[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T& limen::vector::add_( T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return left = limen::vector::add( (const T&) left, right );
	}
#endif
	FOR_EACH(T::size, {
		left[i] += right[i];
	});
	return left;
}
template<typename T>
FORCE_INLINE T& limen::vector::add_( T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::add( (const T&) vector, scalar );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] += scalar;
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::add_( typename T::type_t scalar, T& vector ) {
	return limen::vector::add_( vector, scalar );
}
template<typename T>
FORCE_INLINE T& limen::vector::subtract_( T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return left = limen::vector::subtract( (const T&) left, right );
	}
#endif
	FOR_EACH(T::size, {
		left[i] -= right[i];
	});
	return left;
}
template<typename T>
FORCE_INLINE T& limen::vector::subtract_( T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::subtract( (const T&) vector, scalar );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] -= scalar;
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::subtract_( typename T::type_t scalar, T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::subtract( scalar, (const T&) vector );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] = scalar - vector[i];
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::multiply_( T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return left = limen::vector::multiply( (const T&) left, right );
	}
#endif
	FOR_EACH(T::size, {
		left[i] *= right[i];
	});
	return left;
}
template<typename T>
FORCE_INLINE T& limen::vector::multiply_( T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::multiply( (const T&) vector, scalar );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] *= scalar;
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::multiply_( typename T::type_t scalar, T& vector ) {
	return limen::vector::multiply_( scalar, vector );
}
template<typename T>
FORCE_INLINE T& limen::vector::divide_( T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return left = limen::vector::divide( (const T&) left, right );
	}
#endif
	FOR_EACH(T::size, {
		left[i] /= right[i];
	});
	return left;
}
template<typename T>
FORCE_INLINE T& limen::vector::divide_( T& vector, typename T::type_t scalar ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::divide( (const T&) vector, scalar );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] /= scalar;
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::divide_( typename T::type_t scalar, T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::divide( scalar, (const T&) vector );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] = scalar / vector[i];
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::negate_( T& vector ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return vector = limen::vector::negate( (const T&) vector );
	}
#endif
	FOR_EACH(T::size, {
		vector[i] = -vector[i];
	});
	return vector;
}
template<typename T>
FORCE_INLINE T& limen::vector::normalize_( T& vector ) {
	typename T::type_t norm = limen::vector::norm(vector);
	return ( norm < EPS ) ? T{} : ( vector = limen::vector::divide((const T&) vector, norm) );
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::min( const T& v ) {
	typename T::type_t res = v[0];
	FOR_EACH(T::size - 1, {
		res = std::min( res, v[i + 1] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::min( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::min( left, right );
	}
#endif
	T res = left;
	FOR_EACH(T::size, {
		res[i] = std::min( left[i], right[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::min( const T& vector, typename T::type_t right ) {
	T res = vector;
	FOR_EACH(T::size, {
		res[i] = std::min( res[i], right );
	});
	return res;
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::max( const T& v ) {
	typename T::type_t res = v[0];
	FOR_EACH(T::size - 1, {
		res = std::max( res, v[i+1] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::max( const T& left, const T& right ) {
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::max( left, right );
	}
#endif
	T res;
	FOR_EACH(T::size, {
		res[i] = std::max( left[i], right[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::max( const T& vector, typename T::type_t right ) {
	T res = vector;
	FOR_EACH(T::size, {
		res[i] = std::max( res[i], right );
	});
	return res;
}

template<typename T>
FORCE_INLINE T limen::vector::clamp( const T& vector, const T& min, const T& max ) {
	return limen::vector::max( min, limen::vector::min( vector, max ) );
}
template<typename T>
FORCE_INLINE T limen::vector::clamp( const T& vector, typename T::type_t min, typename T::type_t max ) {
	T res = vector;
	FOR_EACH(T::size, {
		res[i] = std::clamp( res[i], min, max );
	});
	return res;
}
template<typename T>
T limen::vector::pow( const T& vector, const T& v ) {
	T res = vector;
	FOR_EACH(T::size, {
		res[i] = std::pow( res[i], v[i] );
	});
	return res;
}
template<typename T>
T limen::vector::pow( const T& vector, typename T::type_t v ) {
	T res = vector;
	FOR_EACH(T::size, {
		res[i] = std::pow( res[i], v );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::ceil( const T& vector ) {
	T res;
	FOR_EACH(T::size, {
		res[i] = std::ceil( vector[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::floor( const T& vector ) {
	T res;
	FOR_EACH(T::size, {
		res[i] = std::floor( vector[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE T limen::vector::round( const T& vector ) {
	T res;
	FOR_EACH(T::size, {
		res[i] = std::round( vector[i] );
	});
	return res;
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::dot( const T& left, const T& right ) {
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		return MATH_fipr( LIMEN_EZ_VEC4(left, T::size), LIMEN_EZ_VEC4(right, T::size) );
	}
#elif LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::dot( left, right );
	}
#endif
	return limen::vector::sum(limen::vector::multiply(left, right));
}
template<typename T>
float limen::vector::angle( const T& a, const T& b ) {
	auto dot = limen::vector::dot(a, b);
	if ( dot < -1.0f ) dot = -1.0f;
	if ( dot > 1.0f ) dot = 1.0f;
	return acos(dot);
}
template<typename T>
float limen::vector::signedAngle( const T& a, const T& b, const T& axis ) {
	auto unsignedAngle = limen::vector::angle(a, b);
	float cross_x = a.y * b.z - a.z * b.y;
	float cross_y = a.z * b.x - a.x * b.z;
	float cross_z = a.x * b.y - a.y * b.x;
	float sign = (axis.x * cross_x + axis.y * cross_y + axis.z * cross_z) >= 0.0f ? 1.0f : -1.0f;
	return unsignedAngle * sign;
}
template<typename T>
FORCE_INLINE T limen::vector::lerp( const T& from, const T& to, double delta, bool clamp ) {
	if ( clamp ) delta = fmax( 0, fmin(1,delta) );
	// from + ( ( to - from ) * delta )
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T res;
		FOR_EACH(T::size, {
			res[i] = MATH_Lerp( from[i], to[i], delta );
		});
		return res;
	}
#elif LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add(from, limen::simd::mul( limen::simd::sub(to, from), (float) delta) );
	}
#endif
	return limen::vector::add(from, limen::vector::multiply( limen::vector::subtract(to, from), delta ) );
}
template<typename T>
FORCE_INLINE T limen::vector::lerp( const T& from, const T& to, const T& delta, bool clamp ) {
	//delta = fmax( 0, fmin(1,delta) );
	// from + ( ( to - from ) * delta )
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T res;
		FOR_EACH(T::size, {
			res[i] = MATH_Lerp( from[i], to[i], delta[i] );
		});
		return res;
	}
#elif LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add(from, limen::simd::mul( limen::simd::sub(to, from), delta) );
	}
#endif
	return limen::vector::add(from, limen::vector::multiply( limen::vector::subtract(to, from), delta ) );
}
template<typename T>
T limen::vector::slerp( const T& from, const T& to, double delta, bool clamp ) {
	if ( clamp ) delta = fmax( 0, fmin(1,delta) );
	typename T::type_t dot = limen::vector::dot(from, to);
	if ( dot > 0.9995f ) return limen::vector::lerp(from, to, delta, clamp);
	typename T::type_t theta = acos(dot);
	typename T::type_t sTheta = sin(theta);

	typename T::type_t w1 = sin((1.0f - delta) * theta) / sTheta;
	typename T::type_t w2 = sin( delta * theta ) / sTheta;
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add( limen::simd::mul( from, w1 ), limen::simd::mul( to, w2 ) );
	}
#endif
	return limen::vector::add(limen::vector::multiply(from, w1), limen::vector::multiply(to, w2));
}
template<typename T>
FORCE_INLINE T limen::vector::mix( const T& x, const T& y, double a, bool clamp ) {
	if ( clamp ) a = fmax( 0, fmin(1,a) );
	// x * (1.0 - a) + y * a
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::add( limen::simd::mul( x, 1.0f - (float) a ), limen::simd::mul( y, (float) a ) );
	}
#endif
	return limen::vector::add( limen::vector::multiply( x, 1 - a ), limen::vector::multiply( y, a ) );
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::distanceSquared( const T& a, const T& b ) {
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		T delta = limen::vector::subtract(b, a);
		return MATH_Sum_of_Squares( LIMEN_EZ_VEC4( delta, T::size ) );
	}
#elif LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		limen::simd::vector<typename T::type_t> delta = limen::simd::sub( b, a );
		return limen::simd::dot( delta, delta );
	}
#endif
	T delta = limen::vector::subtract( b, a );
	return limen::vector::dot( delta, delta );
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::distance( const T& a, const T& b ) {
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		return MATH_Fast_Sqrt(limen::vector::distanceSquared(a,b));
	}
#endif
	return sqrt( limen::vector::distanceSquared( a, b ) );
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::magnitude( const T& vector ) {
	return limen::vector::dot(vector, vector);
}
template<typename T>
FORCE_INLINE typename T::type_t limen::vector::norm( const T& vector ) {
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( simd_able_v<typename T::type_t> ) {
		return MATH_Fast_Sqrt( limen::vector::magnitude(vector) );
	}
#endif
	return sqrt( limen::vector::magnitude(vector) );
}
template<typename T>
FORCE_INLINE T limen::vector::normalize( const T& vector ) {
#if LIMEN_ENV_DREAMCAST && LIMEN_ENV_DREAMCAST_SIMD
	if constexpr ( std::is_same_v<typename T::type_t, float> ) {
		float magSq = limen::vector::magnitude(vector);
		if ( magSq < EPS2 ) return vector;
		return limen::vector::multiply(vector, MATH_fsrra(magSq));
	}
#elif LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> && std::is_same_v<typename T::type_t, float> ) {
		return limen::simd::normalize( vector );
	}
#endif
	typename T::type_t magSq = limen::vector::magnitude(vector);
	if ( magSq < EPS2 ) return vector;

	return limen::vector::multiply(vector, 1.0f / std::sqrt(magSq));
}

template<typename T>
FORCE_INLINE T limen::vector::clampMagnitude( const T& v, float maxMag ) {
	T res = v;
	float magSq = limen::vector::magnitude( res );
	if ( magSq > (maxMag * maxMag) ) {
		res *= (maxMag / sqrt(magSq));
	}
	return res;
}

template<typename T>
void limen::vector::orthonormalize( T& normal, T& tangent ) {
	normal = limen::vector::normalize( normal );
	T norm = normal;
	T tan = limen::vector::normalize( tangent );
	tangent = limen::vector::subtract( tan, limen::vector::multiply( norm, limen::vector::dot( norm, tan ) ) );
	tangent = limen::vector::normalize( tangent );
}
template<typename T>
T limen::vector::orthonormalize( const T& x, const T& y ) {
	return limen::vector::normalize( limen::vector::subtract( x, limen::vector::multiply( y, limen::vector::dot( y, x ) ) ) );
}
template<typename T>
FORCE_INLINE T limen::vector::cross( const T& a, const T& b ) {
// (scalar on the DC: MATH_Cross_Product is more instructions and overwrites XMTRX, a loaded matrix)
#if LIMEN_USE_SIMD
	if constexpr ( simd_sse_v<T> ) {
		return limen::simd::cross( a, b );
	}
#endif
	T res{
		a.y * b.z - b.y * a.z,
		a.z * b.x - b.z * a.x,
		a.x * b.y - b.x * a.y
	};
	return res;
}
template<typename T>
typename T::type_t limen::vector::mips( const T& size ) {
	uint32_t max = 0;
	FOR_EACH(T::size, {
		max = std::max( max, size[i] );
	});
	return static_cast<uint32_t>(std::floor(std::log2(max))) + 1;
}

template<typename T>
size_t limen::vector::hash( const T& v ) {
	size_t hash = 0;
	FOR_EACH(T::size, {
		limen::hash( hash, v[i] );
	});
	return hash;
}

template<typename T>
limen::stl::string limen::vector::toString( const T& v, const limen::stl::string& s ) {
	limen::stl::string list; // (each as a stream wrote it: a float's %g, a byte as a number)
	FOR_EACH( T::size, {
		if constexpr ( std::is_floating_point_v<std::decay_t<decltype( v[0] )>> ) list += FMT_FORMAT( "{:g}", v[i] );
		else list += FMT_FORMAT( "{}", +v[i] );
		if ( i + 1 < T::size ) list += ", ";
	});
	return FMT_FORMAT( fmt::runtime(s), list );
}

template<typename T, size_t N>
ext::json::Value limen::vector::encode( const pod::Vector<T,N>& v, const ext::json::EncodingSettings& settings ) {
	ext::json::Value json;
	if ( settings.quantize )
		#pragma unroll // GCC unroll T::size
		for ( auto i = 0; i < N; ++i )
			json[i] = limen::quant::quantize_f32u16( v[i] );
	else
		#pragma unroll // GCC unroll T::size
		for ( auto i = 0; i < N; ++i )
			json[i] = v[i];
	return json;
}
template<typename T, size_t N>
pod::Vector<T,N>& limen::vector::decode( const ext::json::Value& json, pod::Vector<T,N>& v ) {
	if ( ext::json::isArray(json) )
		#pragma unroll // GCC unroll T::size
		for ( auto i = 0; i < N && i < json.size(); ++i )
			v[i] = json[i].as<T>(v[i]);
	else if ( ext::json::isObject(json) ) {
		auto i = 0;
		ext::json::forEach(json, [&](const ext::json::Value& c){
			if ( i >= N ) return;
			v[i] = c.as<T>(v[i]);
			++i;
		});
	}
	return v;
}
template<typename T, size_t N>
pod::Vector<T,N> limen::vector::decode( const ext::json::Value& json, const pod::Vector<T,N>& _v ) {
	pod::Vector<T,N> v = _v;
	if ( ext::json::isArray(json) )
		#pragma unroll // GCC unroll T::size
		for ( auto i = 0; i < N && i < json.size(); ++i )
			v[i] = json[i].as<T>(_v[i]);
	else if ( ext::json::isObject(json) ) {
		auto i = 0;
		ext::json::forEach(json, [&](const ext::json::Value& c){
			if ( i >= N ) return;
			v[i] = c.as<T>(_v[i]);
			++i;
		});
	}
	return v;
}