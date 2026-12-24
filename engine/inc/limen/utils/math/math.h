#pragma once

#include <limen/config.h>
#include <bit>
#include <cstdint>
#include "hash.h"

#if LIMEN_ENV_DREAMCAST
	#include "sh4.h"
	#include <dc/matrix.h>
	#define LIMEN_EZ_VEC4(vec, size) vec[0], size > 1 ? vec[1] : 0, size > 2 ? vec[2] : 0, size > 3 ? vec[3] : 0

	#undef M_PI
#endif


#define NUM pod::Math::num_t
#ifdef M_PI
	#undef M_PI
#endif
#define M_PI 3.141592653589793f
#define EPS 1.0e-6f
#define EPS2 (EPS * EPS)

#define RAD_2_DEG (180.0f / M_PI)
#define DEG_2_RAD (M_PI / 180.0f)

namespace pod {
	namespace Math {
		typedef float num_t;
	}
}

namespace {
// Sometimes uint isn't declared
	typedef unsigned int uint;
}
namespace limen {
	namespace quant {
		// a float as a half's bits, and back (here, not in quant.h, as a vector's encoding is by them)
		uint16_t LIMEN_API quantize_f32u16( float );
		float LIMEN_API dequantize_u16f32( uint16_t );
	}
	namespace math {

		template<typename T>
		inline T lerp( const T& a, const T& b, double f ) {
			return a + f * (b - a);
		}

		// a NaN, and a number neither NaN nor infinite, by their bits: -ffast-math (the Dreamcast's) folds std::isnan/isfinite to false/true
		inline bool isNaN( float x ) { return ( std::bit_cast<uint32_t>( x ) & 0x7FFFFFFFu ) > 0x7F800000u; }
		inline bool isNaN( double x ) { return ( std::bit_cast<uint64_t>( x ) & 0x7FFFFFFFFFFFFFFFull ) > 0x7FF0000000000000ull; }
		inline bool isFinite( float x ) { return ( std::bit_cast<uint32_t>( x ) & 0x7F800000u ) != 0x7F800000u; }
		inline bool isFinite( double x ) { return ( std::bit_cast<uint64_t>( x ) & 0x7FF0000000000000ull ) != 0x7FF0000000000000ull; }
	}
}
