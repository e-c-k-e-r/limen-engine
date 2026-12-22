#pragma once

#include <limen/config.h>
#include <cstdint>
#include <cstddef>
#include <cstring>

// the PVR's own data: the tile accelerator's (TA) parameters, 32 bytes each, and the texture layouts the PVR reads
// the bits are the hardware's (KallistiOS's dc/pvr/pvr_header.h names the same fields); nothing here needs KallistiOS, so the PC makes the same bytes the Dreamcast sends
namespace ext {
	namespace pvr {
		enum class List : uint8_t { OP = 0, OP_MODIFIER = 1, TR = 2, TR_MODIFIER = 3, PT = 4 }; // opaque, opaque modifier volumes, translucent, translucent modifier volumes, punch-through (KallistiOS's names: Windows has OPAQUE as a macro)
		enum class Depth : uint8_t { NEVER, LESS, EQUAL, LEQUAL, GREATER, NOTEQUAL, GEQUAL, ALWAYS }; // a pixel's 1/w against the one there
		enum class Cull : uint8_t { NONE, SMALL, CCW, CW }; // as wound on the screen (y down)
		enum class Blend : uint8_t { ZERO, ONE, OTHER_COLOR, INVERSE_OTHER_COLOR, SOURCE_ALPHA, INVERSE_SOURCE_ALPHA, DESTINATION_ALPHA, INVERSE_DESTINATION_ALPHA }; // (OTHER_COLOR: the destination's for the source factor, the source's for the destination's)
		enum class Fog : uint8_t { TABLE, VERTEX, NONE, TABLE2 };
		// how a textured pixel combines t, the texel, and c, the vertex colour (KallistiOS's names)
		enum class Shading : uint8_t {
			REPLACE, // t
			MODULATE, // rgb: c t, a: t
			DECAL, // rgb: t a(t) + c (1 - a(t)), a: c
			MODULATE_ALPHA, // c t
		};
		enum class Filter : uint8_t { NEAREST, BILINEAR, TRILINEAR1, TRILINEAR2 };
		enum class Pixel : uint8_t { ARGB1555, RGB565, ARGB4444, YUV422, BUMP, PAL4, PAL8 };

		// a parameter's control word, the first of its 32 bytes
		namespace pcw {
			constexpr uint32_t TYPE_SHIFT = 29, TYPE_MASK = 7u << 29;
			constexpr uint32_t END_OF_LIST = 0u << 29, USER_CLIP = 1u << 29, OBJECT_LIST_SET = 2u << 29, POLYGON = 4u << 29, SPRITE = 5u << 29, VERTEX = 7u << 29;
			constexpr uint32_t END_OF_STRIP = 1u << 28;
			constexpr uint32_t LIST_SHIFT = 24, LIST_MASK = 7u << 24;
			constexpr uint32_t GROUP = 1u << 23; // the strip length and clip mode that follow are taken
			constexpr uint32_t STRIP_LENGTH_SHIFT = 18, STRIP_LENGTH_MASK = 3u << 18;
			constexpr uint32_t CLIP_SHIFT = 16, CLIP_MASK = 3u << 16;
			constexpr uint32_t MODIFIER = 1u << 7, MODIFIER_NORMAL = 1u << 6;
			constexpr uint32_t COLOR_SHIFT = 4, COLOR_MASK = 3u << 4; // 0: packed ARGB, 1: floats, 2: intensity, 3: the last intensity
			constexpr uint32_t TEXTURE = 1u << 3, OFFSET = 1u << 2, GOURAUD = 1u << 1, UV16 = 1u << 0;
		}

		// a polygon header: what the vertices after it are drawn with
		struct LIMEN_API Header {
			uint32_t cmd = 0; // control word
			uint32_t mode1 = 0; // ISP: depth compare, culling, depth write
			uint32_t mode2 = 0; // TSP: blending, fog, texture sampling, shading, texture size
			uint32_t mode3 = 0; // texture: format, layout, address
			uint32_t extra[4] = {}; // (intensity colours, the inside of a modifier volume, a sprite's colours)
		};
		// a vertex: packed colours, 32-bit UVs; z is 1/w
		struct LIMEN_API Vertex {
			uint32_t flags = 0; // pcw::VERTEX, | pcw::END_OF_STRIP on a strip's last
			float x = 0.0f, y = 0.0f, z = 0.0f;
			float u = 0.0f, v = 0.0f;
			uint32_t argb = 0, oargb = 0; // colour, offset colour
		};
		static_assert( sizeof( Header ) == 32 && sizeof( Vertex ) == 32, "the TA takes 32 bytes a parameter" );

		// a texture as the PVR reads it: where it is in video memory and how it is laid out
		struct LIMEN_API TextureLayout {
			uint32_t address = 0; // in video memory, a multiple of 8
			uint16_t width = 0, height = 0; // powers of two, 8 to 1024
			Pixel pixel = Pixel::ARGB1555;
			bool twiddled = true;
			bool vq = false; // a 2 KB codebook of 2x2 texels, then a byte for each 2x2
			bool mipmap = false; // its levels, smallest first, before it
			bool stride = false; // (not twiddled) its row length is the frame's texture stride
		};
		// a header, field by field (compile makes its words, describe reads them back)
		struct LIMEN_API HeaderDesc {
			List list = List::OP;
			uint8_t stripLength = 1; // 0-3: 1, 2, 4 or 6 triangles the TA keeps a piece (KallistiOS's default 2)
			uint8_t clip = 0; // user clip: 0 off, 2 inside, 3 outside
			bool gouraud = true;
			bool offset = false; // the vertices' offset colour is added
			bool modifier = false; // modifier volumes change it
			Depth depth = Depth::GEQUAL;
			bool depthWrite = true;
			Cull cull = Cull::NONE;
			Blend source = Blend::ONE, destination = Blend::ZERO;
			bool sourceAccumulator = false, destinationAccumulator = false; // (the second accumulation buffer)
			Fog fog = Fog::NONE;
			bool colorClamp = false;
			bool alpha = false; // the vertex colours' alpha is used (else 1)
			struct {
				bool enabled = false;
				TextureLayout layout;
				Shading shading = Shading::MODULATE;
				Filter filter = Filter::BILINEAR;
				bool ignoreAlpha = false; // its alpha is taken as 1
				bool clampU = false, clampV = false, flipU = false, flipV = false;
				uint8_t mipBias = 4; // 0-15, 4: none (the D adjust's 1.0)
				bool supersample = false;
			} texture;
		};
		Header LIMEN_API compile( const HeaderDesc& );
		HeaderDesc LIMEN_API describe( const Header& );

		// modifier volumes: closed meshes of triangles in a modifier list that mark the pixels inside them, against what its list (opaque and
		// punch-through for OP_MODIFIER) left there: each triangle in front of a pixel's surface turns it over, and at a volume's last triangle the
		// pixels turned an odd number of times are inside. A polygon with `modifier` is drawn darker inside one, by the frame's shadow scale ("cheap shadow")
		enum class Volume : uint8_t { OTHER, INCLUDE_LAST, EXCLUDE_LAST }; // (the header's: the triangle after it is the last of an inclusion / exclusion volume)
		Header LIMEN_API compileVolume( List list, Volume instruction, Cull cull = Cull::NONE );
		Volume LIMEN_API volumeOf( const Header& );
		// a volume's triangle: its corners' screen x, y and 1/w; 64 bytes, two parameters
		struct LIMEN_API VolumeTriangle {
			uint32_t flags = pcw::VERTEX | pcw::END_OF_STRIP;
			float a[3] = {}, b[3] = {}, c[3] = {};
			uint32_t pad[6] = {};
		};
		static_assert( sizeof( VolumeTriangle ) == 64, "the TA takes a modifier volume's triangle in 64 bytes" );

		// fog: the colour a pixel goes to by its 1/w read in a table (table fog) or by its offset colour's alpha (vertex fog, the offset colour on)
		// the table's 128 entries each span a range of 1/w times the density, clamped to 1-256 (1 the farthest): entry i from 2^(i / 16) (1 + (i % 16) / 16)
		// to the next, its high byte the fog at its start and its low byte at its end (as Flycast reads it and KallistiOS's pvr_fog_table_custom writes it)
		struct LIMEN_API FogTable {
			uint32_t color = 0; // FOG_COL_RAM: table fog's (RGB)
			uint32_t vertexColor = 0; // FOG_COL_VERT: vertex fog's
			uint16_t density = 0; // FOG_DENSITY: a 1.7 mantissa in its high byte, a signed exponent in its low
			uint16_t table[128] = {}; // FOG_TABLE, a register each
			float key[8] = { 0, 0, 0, -1, 0, 0, 0, 0 }; // the inputs the table was built from, rebuilt when they change (the encoder's: the water's colour and end; or a distance's colour, -2, and its from, to and most, 1)

			// the density as a number, and the register for one (its mantissa cut to 7 bits, as KallistiOS's pvr_fog_far_depth does)
			float scale() const;
			static uint16_t densityOf( float scale );
			// 0-255: the table at a 1/w (scale: scale(), read once)
			FORCE_INLINE uint8_t at( float invW, float scale ) const {
				float z = invW * scale;
				if ( !( z > 1.0f ) ) z = 1.0f;
				else if ( z > 255.99998f ) z = 255.99998f;
				uint32_t bits;
				memcpy( &bits, &z, sizeof( bits ) );
				const uint32_t entry = ( ( ( bits >> 23 ) - 127 ) << 4 ) | ( ( bits >> 19 ) & 15 ); // its exponent, then its mantissa's top 4 bits
				const float high = (float) ( table[entry] >> 8 ), low = (float) ( table[entry] & 255 );
				return (uint8_t) ( high + ( low - high ) * ( ( bits & 0x7FFFF ) * ( 1.0f / 524288.0f ) ) + 0.5f );
			}
			// the table of a fog of the eye's depth (0-1 at a depth), as far as `far` (where the farthest entry starts), and the density that makes it so
			template<typename F> void make( float far, F&& fog ) {
				density = densityOf( far );
				const float s = scale();
				uint8_t value[129];
				for ( uint32_t i = 0; i <= 128; ++i ) {
					const float scaled = ( 1.0f + ( i & 15 ) / 16.0f ) * (float) ( 1u << ( i >> 4 ) ); // (where entry i starts, 128: where the last ends)
					const float f = fog( s / scaled );
					value[i] = (uint8_t) ( ( f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f ) * 255.0f + 0.5f );
				}
				for ( uint32_t i = 0; i < 128; ++i ) table[i] = (uint16_t) ( ( value[i] << 8 ) | value[i + 1] );
			}
		};

		// a colour, 0-1 each, as the PVR's packed 32-bit ARGB
		uint32_t LIMEN_API argb( float r, float g, float b, float a );

		// texel (x, y)'s place in a twiddled texture: square blocks of the shorter side, each in Morton order with y the lower bit
		uint32_t LIMEN_API twiddled( uint32_t x, uint32_t y, uint32_t width, uint32_t height );
		// RGBA8 pixels into 16-bit texels of a pixel format (ARGB1555, RGB565, ARGB4444), twiddled or row by row
		void LIMEN_API convert( const uint8_t* rgba, uint32_t width, uint32_t height, Pixel pixel, bool twiddle, uint16_t* out );
		// one 16-bit texel back to RGBA8
		void LIMEN_API unpack( uint16_t texel, Pixel pixel, uint8_t rgba[4] );
	}
}
