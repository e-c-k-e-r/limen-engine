#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <cstring>

namespace limen {
	namespace quant {

		inline uint16_t quantize( float f ) { return quantize_f32u16( f ); }
		inline float dequantize( uint16_t h ) { return dequantize_u16f32( h ); }

		// a colour of any brightness as RGBE: three 8-bit mantissas (bytes 0-2) over a shared exponent (byte 3), as the lightmaps keep it:
		// a channel is m / 255 x 2^(e - 128), each to the nearest; 0 is black (as is what is under a millionth)
		void LIMEN_API encodeRGBE( const pod::Vector3f&, uint8_t rgbe[4] );
		inline uint32_t encodeRGBE( const pod::Vector3f& c ) {
			uint8_t rgbe[4];
			encodeRGBE( c, rgbe );
			return rgbe[0] | ( rgbe[1] << 8 ) | ( rgbe[2] << 16 ) | ( (uint32_t) rgbe[3] << 24 );
		}
		inline pod::Vector3f decodeRGBE( uint32_t c ) {
			const uint32_t e = c >> 24;
			if ( e < 2 ) return { 0, 0, 0 };
			const uint32_t bits = ( e - 1 ) << 23; // (2^(e - 128) as a float)
			float scale;
			memcpy( &scale, &bits, sizeof( scale ) );
			scale *= 1.0f / 255.0f;
			return { ( c & 255 ) * scale, ( ( c >> 8 ) & 255 ) * scale, ( ( c >> 16 ) & 255 ) * scale };
		}
		inline pod::Vector3f decodeRGBE( const uint8_t rgbe[4] ) { return decodeRGBE( rgbe[0] | ( rgbe[1] << 8 ) | ( rgbe[2] << 16 ) | ( (uint32_t) rgbe[3] << 24 ) ); }
	}
}