#if LIMEN_USE_VALVE
#include <limen/ext/valve/sky.h>
#include <algorithm>
#include <cmath>

size_t ext::valve::skyFaceOf( const pod::Vector3f& direction, float& s, float& t ) {
	// source axes: x forward, y left, z up, engine x is -y, y is z, z is x
	const float x = direction.z, y = -direction.x, z = direction.y;
	const float ax = std::abs( x ), ay = std::abs( y ), az = std::abs( z );
	size_t face = 0;
	float a = ax;
	// stock cube map faces `rt lf bk ft` are where the loader puts them
	if ( ax >= ay && ax >= az ) { face = x >= 0 ? 3 : 2; s = x >= 0 ? y : -y; t = -z; }
	else if ( ay >= az ) { a = ay; face = y >= 0 ? 0 : 1; s = y >= 0 ? -x : x; t = -z; }
	else { a = az; face = z >= 0 ? 4 : 5; s = z >= 0 ? y : -y; t = x; }
	if ( a <= 0.0f ) { s = t = 0.0f; return 0; }
	s /= a; t /= a;
	return face;
}

namespace {
	// the way each texel of a cube map's layer looks, as the graphics APIs have it
	pod::Vector3f layerDirection( size_t layer, float sc, float tc ) {
		switch ( layer ) {
			case 0: return { 1.0f, -tc, -sc };
			case 1: return { -1.0f, -tc, sc };
			case 2: return { sc, 1.0f, tc };
			case 3: return { sc, -1.0f, -tc };
			case 4: return { sc, -tc, 1.0f };
			default: return { -sc, -tc, -1.0f };
		}
	}
}

void ext::valve::skyPaint( uint32_t size, const pod::Vector3f& top, const pod::Vector3f& bottom, float fadeBias, const pod::Vector3f& sunDirection, float sunSize, const pod::Vector3f& sun, limen::stl::vector<uint8_t>& pixels ) {
	pixels.assign( (size_t) size * size * 6 * 4, 255 );
	const float sunLength = std::sqrt( sunDirection.x * sunDirection.x + sunDirection.y * sunDirection.y + sunDirection.z * sunDirection.z );
	const float sunCos = std::cos( std::max( sunSize, 0.0f ) * 0.5f * 3.14159265f / 180.0f );
	const float exponent = std::max( fadeBias, 0.01f );
	for ( size_t layer = 0; layer < 6; ++layer ) for ( uint32_t j = 0; j < size; ++j ) for ( uint32_t i = 0; i < size; ++i ) {
		const auto d = layerDirection( layer, 2.0f * ( (float) i + 0.5f ) / (float) size - 1.0f, 2.0f * ( (float) j + 0.5f ) / (float) size - 1.0f );
		const float length = std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z );
		// Source's axes: z up is engine y, x is engine z, y is engine -x
		const pod::Vector3f s = { d.z / length, -d.x / length, d.y / length };
		const float t = std::pow( std::clamp( s.z, 0.0f, 1.0f ), exponent );
		float c[3] = { bottom.x + ( top.x - bottom.x ) * t, bottom.y + ( top.y - bottom.y ) * t, bottom.z + ( top.z - bottom.z ) * t };
		if ( sunSize > 0.0f && sunLength > 0.0f && ( s.x * sunDirection.x + s.y * sunDirection.y + s.z * sunDirection.z ) / sunLength >= sunCos ) { c[0] = sun.x; c[1] = sun.y; c[2] = sun.z; }
		uint8_t* out = &pixels[( ( layer * size + j ) * size + i ) * 4];
		for ( size_t k = 0; k < 3; ++k ) out[k] = (uint8_t) std::clamp( c[k] * 255.0f + 0.5f, 0.0f, 255.0f );
	}
}

void ext::valve::skyNarrow( const uint16_t* rgba, size_t texels, limen::stl::vector<uint8_t>& pixels ) {
	auto half = []( uint16_t h ) {
		if ( h & 0x8000 ) return 0.0f;
		const int exponent = ( h >> 10 ) & 31, mantissa = h & 1023;
		return exponent == 0 ? std::ldexp( (float) mantissa, -24 ) : exponent == 31 ? 65504.0f : std::ldexp( (float) ( mantissa | 1024 ), exponent - 25 );
	};
	pixels.resize( texels * 4 );
	for ( size_t k = 0; k < texels; ++k ) {
		for ( size_t c = 0; c < 3; ++c ) pixels[k * 4 + c] = (uint8_t) ( std::clamp( half( rgba[k * 4 + c] ), 0.0f, 1.0f ) * 255.0f + 0.5f );
		pixels[k * 4 + 3] = 255;
	}
}

bool ext::valve::skyToCube( const SkyFace faces[6], uint32_t size, limen::stl::vector<uint8_t>& pixels ) {
	if ( size == 0 ) return false;
	for ( size_t i = 0; i < 6; ++i ) if ( !faces[i].pixels || faces[i].width == 0 || faces[i].height == 0 ) return false;
	pixels.assign( (size_t) size * size * 6 * 4, 255 );
	auto sample = [&]( const SkyFace& face, float s, float t, uint8_t* out ) {
		const float x = std::clamp( ( s + 1.0f ) * 0.5f * (float) face.width - 0.5f, 0.0f, (float) face.width - 1.0f );
		const float y = std::clamp( ( t + 1.0f ) * 0.5f * (float) face.height - 0.5f, 0.0f, (float) face.height - 1.0f );
		const uint32_t x0 = (uint32_t) x, y0 = (uint32_t) y;
		const uint32_t x1 = std::min( x0 + 1, face.width - 1 ), y1 = std::min( y0 + 1, face.height - 1 );
		const float fx = x - (float) x0, fy = y - (float) y0;
		for ( size_t c = 0; c < 3; ++c ) {
			const float a = face.pixels[( (size_t) y0 * face.width + x0 ) * 4 + c] * ( 1 - fx ) + face.pixels[( (size_t) y0 * face.width + x1 ) * 4 + c] * fx;
			const float b = face.pixels[( (size_t) y1 * face.width + x0 ) * 4 + c] * ( 1 - fx ) + face.pixels[( (size_t) y1 * face.width + x1 ) * 4 + c] * fx;
			out[c] = (uint8_t) std::clamp( a * ( 1 - fy ) + b * fy + 0.5f, 0.0f, 255.0f );
		}
	};
	for ( size_t layer = 0; layer < 6; ++layer ) {
		for ( uint32_t j = 0; j < size; ++j ) {
			for ( uint32_t i = 0; i < size; ++i ) {
				const float sc = 2.0f * ( (float) i + 0.5f ) / (float) size - 1.0f;
				const float tc = 2.0f * ( (float) j + 0.5f ) / (float) size - 1.0f;
				const pod::Vector3f d = layerDirection( layer, sc, tc );
				float s = 0.0f, t = 0.0f;
				const size_t face = ext::valve::skyFaceOf( d, s, t );
				sample( faces[face], s, t, &pixels[( ( layer * size + j ) * size + i ) * 4] );
			}
		}
	}
	return true;
}
#endif
