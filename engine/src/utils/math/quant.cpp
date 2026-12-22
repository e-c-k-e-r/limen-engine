#include <limen/utils/math/quant.h>
#include <cmath>
#include <algorithm>

// credit: https://github.com/zeux/meshoptimizer/blob/master/src/quantization.cpp
uint16_t LIMEN_API limen::quant::quantize_f32u16( float v ) {
	union { float f; uint32_t ui; } u = {v};
	uint32_t ui = u.ui;

	int s = (ui >> 16) & 0x8000;
	int em = ui & 0x7fffffff;

	int h = (em - (112 << 23) + (1 << 12)) >> 13;
	h = (em < (113 << 23)) ? 0 : h;
	h = (em >= (143 << 23)) ? 0x7c00 : h;
	h = (em > (255 << 23)) ? 0x7e00 : h;

	uint16_t res = (s | h);
	return res;
}
float LIMEN_API limen::quant::dequantize_u16f32( uint16_t h ) {
	uint32_t s = unsigned(h & 0x8000) << 16;
	int em = h & 0x7fff;
	int r = (em + (112 << 10)) << 13;
	r = (em < (1 << 10)) ? 0 : r;
	r += (em >= (31 << 10)) ? (112 << 23) : 0;

	union { float f; uint32_t ui; } u;
	u.ui = s | r;

	return u.f;
}

void LIMEN_API limen::quant::encodeRGBE( const pod::Vector3f& c, uint8_t rgbe[4] ) {
	const float most = std::max( { c.x, c.y, c.z } );
	if ( !( most > 1.0e-6f ) ) { rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0; return; }
	int e = 0;
	std::frexp( most, &e ); // (most = f x 2^e, f in [0.5, 1))
	const float scale = std::ldexp( 255.0f, -e );
	auto m = [&]( float v ) { return (uint8_t) std::min( 255.0f, std::max( 0.0f, v * scale + 0.5f ) ); };
	rgbe[0] = m( c.x ); rgbe[1] = m( c.y ); rgbe[2] = m( c.z );
	rgbe[3] = (uint8_t) std::clamp( e + 128, 2, 255 );
}
