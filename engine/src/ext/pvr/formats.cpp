#if LIMEN_USE_PVR

#include <limen/ext/pvr/formats.h>
#include <algorithm>
#include <cmath>

namespace {
	constexpr uint32_t field( uint32_t value, uint32_t shift, uint32_t bits ) { return ( value & ( ( 1u << bits ) - 1 ) ) << shift; }
	constexpr uint32_t get( uint32_t word, uint32_t shift, uint32_t bits ) { return ( word >> shift ) & ( ( 1u << bits ) - 1 ); }
	uint32_t log2( uint32_t size ) { uint32_t n = 0; while ( ( 1u << n ) < size ) ++n; return n; }
}

// the same words as KallistiOS's pvr_poly_compile for the same fields (a packed-colour polygon)
ext::pvr::Header ext::pvr::compile( const HeaderDesc& desc ) {
	Header h;
	const bool textured = desc.texture.enabled;
	h.cmd = pcw::POLYGON | pcw::GROUP
		| field( (uint32_t) desc.list, pcw::LIST_SHIFT, 3 )
		| field( desc.stripLength, pcw::STRIP_LENGTH_SHIFT, 2 )
		| field( desc.clip, pcw::CLIP_SHIFT, 2 )
		| ( desc.modifier ? pcw::MODIFIER : 0 )
		| ( textured ? pcw::TEXTURE : 0 )
		| ( desc.offset ? pcw::OFFSET : 0 )
		| ( desc.gouraud ? pcw::GOURAUD : 0 );

	h.mode1 = field( (uint32_t) desc.depth, 29, 3 )
		| field( (uint32_t) desc.cull, 27, 2 )
		| ( desc.depthWrite ? 0 : 1u << 26 )
		| ( textured ? 1u << 25 : 0 );

	h.mode2 = field( (uint32_t) desc.source, 29, 3 )
		| field( (uint32_t) desc.destination, 26, 3 )
		| ( desc.sourceAccumulator ? 1u << 25 : 0 )
		| ( desc.destinationAccumulator ? 1u << 24 : 0 )
		| field( (uint32_t) desc.fog, 22, 2 )
		| ( desc.colorClamp ? 1u << 21 : 0 )
		| ( desc.alpha ? 1u << 20 : 0 );

	if ( textured ) {
		const auto& t = desc.texture;
		const auto& layout = t.layout;
		h.mode2 |= ( t.ignoreAlpha ? 1u << 19 : 0 )
			| ( t.flipU ? 1u << 18 : 0 ) | ( t.flipV ? 1u << 17 : 0 )
			| ( t.clampU ? 1u << 16 : 0 ) | ( t.clampV ? 1u << 15 : 0 )
			| field( (uint32_t) t.filter, 13, 2 )
			| ( t.supersample ? 1u << 12 : 0 )
			| field( t.mipBias, 8, 4 )
			| field( (uint32_t) t.shading, 6, 2 )
			| field( ::log2( layout.width ) - 3, 3, 3 )
			| field( ::log2( layout.height ) - 3, 0, 3 );
		h.mode3 = ( layout.mipmap ? 1u << 31 : 0 )
			| ( layout.vq ? 1u << 30 : 0 )
			| field( (uint32_t) layout.pixel, 27, 3 )
			| ( layout.twiddled ? 0 : 1u << 26 )
			| ( layout.stride ? 1u << 25 : 0 )
			| field( ( layout.address & 0x7FFFFF ) >> 3, 0, 25 );
	}
	return h;
}

ext::pvr::HeaderDesc ext::pvr::describe( const Header& h ) {
	HeaderDesc desc;
	desc.list = (List) get( h.cmd, pcw::LIST_SHIFT, 3 );
	desc.stripLength = get( h.cmd, pcw::STRIP_LENGTH_SHIFT, 2 );
	desc.clip = get( h.cmd, pcw::CLIP_SHIFT, 2 );
	desc.modifier = h.cmd & pcw::MODIFIER;
	desc.offset = h.cmd & pcw::OFFSET;
	desc.gouraud = h.cmd & pcw::GOURAUD;

	desc.depth = (Depth) get( h.mode1, 29, 3 );
	desc.cull = (Cull) get( h.mode1, 27, 2 );
	desc.depthWrite = !get( h.mode1, 26, 1 );

	desc.source = (Blend) get( h.mode2, 29, 3 );
	desc.destination = (Blend) get( h.mode2, 26, 3 );
	desc.sourceAccumulator = get( h.mode2, 25, 1 );
	desc.destinationAccumulator = get( h.mode2, 24, 1 );
	desc.fog = (Fog) get( h.mode2, 22, 2 );
	desc.colorClamp = get( h.mode2, 21, 1 );
	desc.alpha = get( h.mode2, 20, 1 );

	auto& t = desc.texture;
	t.enabled = h.cmd & pcw::TEXTURE;
	if ( t.enabled ) {
		t.ignoreAlpha = get( h.mode2, 19, 1 );
		t.flipU = get( h.mode2, 18, 1 ); t.flipV = get( h.mode2, 17, 1 );
		t.clampU = get( h.mode2, 16, 1 ); t.clampV = get( h.mode2, 15, 1 );
		t.filter = (Filter) get( h.mode2, 13, 2 );
		t.supersample = get( h.mode2, 12, 1 );
		t.mipBias = get( h.mode2, 8, 4 );
		t.shading = (Shading) get( h.mode2, 6, 2 );
		auto& layout = t.layout;
		layout.width = 8u << get( h.mode2, 3, 3 );
		layout.height = 8u << get( h.mode2, 0, 3 );
		layout.mipmap = get( h.mode3, 31, 1 );
		layout.vq = get( h.mode3, 30, 1 );
		layout.pixel = (Pixel) get( h.mode3, 27, 3 );
		layout.twiddled = !get( h.mode3, 26, 1 );
		layout.stride = get( h.mode3, 25, 1 );
		layout.address = get( h.mode3, 0, 25 ) << 3;
	}
	return desc;
}

// the same words as KallistiOS's pvr_mod_compile
ext::pvr::Header ext::pvr::compileVolume( List list, Volume instruction, Cull cull ) {
	Header h;
	h.cmd = pcw::POLYGON | field( (uint32_t) list, pcw::LIST_SHIFT, 3 ) | ( instruction != Volume::OTHER ? pcw::MODIFIER_NORMAL : 0 ); // (bit 6: the next triangle is the volume's last)
	h.mode1 = field( (uint32_t) instruction, 29, 2 ) | field( (uint32_t) cull, 27, 2 );
	return h;
}
ext::pvr::Volume ext::pvr::volumeOf( const Header& h ) { return (Volume) get( h.mode1, 29, 2 ); }

uint32_t ext::pvr::argb( float r, float g, float b, float a ) {
	auto byte = []( float v ) -> uint32_t { return (uint32_t) ( std::clamp( v, 0.0f, 1.0f ) * 255.0f + 0.5f ); }; // (rounded without lround: a call on the SH4)
	return ( byte( a ) << 24 ) | ( byte( r ) << 16 ) | ( byte( g ) << 8 ) | byte( b );
}

float ext::pvr::FogTable::scale() const {
	return ( density >> 8 ) / 128.0f * std::ldexp( 1.0f, (int8_t) ( density & 255 ) );
}
uint16_t ext::pvr::FogTable::densityOf( float scale ) {
	if ( !( scale >= 1.0e-30f ) ) scale = 1.0e-30f;
	else if ( scale > 1.0e30f ) scale = 1.0e30f;
	uint32_t bits;
	memcpy( &bits, &scale, sizeof( bits ) );
	const int8_t exponent = (int8_t) ( (int) ( ( bits >> 23 ) & 255 ) - 127 );
	return (uint16_t) ( ( ( 0x80u | ( ( bits >> 16 ) & 0x7F ) ) << 8 ) | (uint8_t) exponent );
}

uint32_t ext::pvr::twiddled( uint32_t x, uint32_t y, uint32_t width, uint32_t height ) {
	const uint32_t side = std::min( width, height );
	uint32_t block = 0;
	if ( width > height ) { block = x / side; x %= side; }
	else if ( height > width ) { block = y / side; y %= side; }
	uint32_t index = 0;
	for ( uint32_t bit = 0; ( 1u << bit ) < side; ++bit ) {
		index |= ( ( y >> bit ) & 1u ) << ( 2 * bit );
		index |= ( ( x >> bit ) & 1u ) << ( 2 * bit + 1 );
	}
	return block * side * side + index;
}

namespace {
	uint32_t bits( uint8_t v, uint32_t n ) { return ( (uint32_t) v * ( ( 1u << n ) - 1 ) + 127 ) / 255; } // 8 bits to n, rounded
	uint8_t expand( uint32_t v, uint32_t n ) { return (uint8_t) ( ( v * 255 + ( ( 1u << n ) - 1 ) / 2 ) / ( ( 1u << n ) - 1 ) ); } // n bits to 8
}

void ext::pvr::convert( const uint8_t* rgba, uint32_t width, uint32_t height, Pixel pixel, bool twiddle, uint16_t* out ) {
	for ( uint32_t y = 0; y < height; ++y ) for ( uint32_t x = 0; x < width; ++x ) {
		const uint8_t* p = rgba + ( (size_t) y * width + x ) * 4;
		uint16_t texel = 0;
		switch ( pixel ) {
			case Pixel::ARGB1555: texel = ( p[3] >= 128 ? 0x8000 : 0 ) | ( ::bits( p[0], 5 ) << 10 ) | ( ::bits( p[1], 5 ) << 5 ) | ::bits( p[2], 5 ); break;
			case Pixel::RGB565: texel = ( ::bits( p[0], 5 ) << 11 ) | ( ::bits( p[1], 6 ) << 5 ) | ::bits( p[2], 5 ); break;
			case Pixel::ARGB4444: texel = ( ::bits( p[3], 4 ) << 12 ) | ( ::bits( p[0], 4 ) << 8 ) | ( ::bits( p[1], 4 ) << 4 ) | ::bits( p[2], 4 ); break;
			default: break;
		}
		out[ twiddle ? twiddled( x, y, width, height ) : y * width + x ] = texel;
	}
}

void ext::pvr::unpack( uint16_t t, Pixel pixel, uint8_t rgba[4] ) {
	switch ( pixel ) {
		case Pixel::ARGB1555:
			rgba[0] = ::expand( ( t >> 10 ) & 31, 5 ); rgba[1] = ::expand( ( t >> 5 ) & 31, 5 ); rgba[2] = ::expand( t & 31, 5 ); rgba[3] = ( t & 0x8000 ) ? 255 : 0;
			break;
		case Pixel::RGB565:
			rgba[0] = ::expand( ( t >> 11 ) & 31, 5 ); rgba[1] = ::expand( ( t >> 5 ) & 63, 6 ); rgba[2] = ::expand( t & 31, 5 ); rgba[3] = 255;
			break;
		case Pixel::ARGB4444:
			rgba[0] = ::expand( ( t >> 8 ) & 15, 4 ); rgba[1] = ::expand( ( t >> 4 ) & 15, 4 ); rgba[2] = ::expand( t & 15, 4 ); rgba[3] = ::expand( ( t >> 12 ) & 15, 4 );
			break;
		default: rgba[0] = rgba[1] = rgba[2] = rgba[3] = 0; break;
	}
}

#endif
