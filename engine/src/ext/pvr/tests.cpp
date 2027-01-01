#if LIMEN_USE_PVR

#include <limen/ext/pvr/formats.h>
#include <limen/ext/pvr/vram.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/memory/vector.h>
#include <cstring>

#if LIMEN_USE_DC_TEXCONV
#include <texconv/twiddler.h>
#endif

// a header's fields come back as they were put in, through the hardware's words
TEST(PVR_HeaderFieldsRoundTrip, {
	ext::pvr::HeaderDesc desc;
	desc.list = ext::pvr::List::PT;
	desc.stripLength = 3; desc.clip = 2;
	desc.gouraud = false; desc.offset = true; desc.modifier = true;
	desc.depth = ext::pvr::Depth::LEQUAL; desc.depthWrite = false; desc.cull = ext::pvr::Cull::CW;
	desc.source = ext::pvr::Blend::SOURCE_ALPHA; desc.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
	desc.destinationAccumulator = true;
	desc.fog = ext::pvr::Fog::TABLE2; desc.colorClamp = true; desc.alpha = true;
	auto& t = desc.texture;
	t.enabled = true;
	t.layout = { 0x123460, 256, 32, ext::pvr::Pixel::ARGB4444, true, true, true, false };
	t.shading = ext::pvr::Shading::DECAL; t.filter = ext::pvr::Filter::TRILINEAR2;
	t.ignoreAlpha = true; t.clampU = true; t.flipV = true; t.mipBias = 9; t.supersample = true;

	const auto back = ext::pvr::describe( ext::pvr::compile( desc ) );
	EXPECT_EQ( (int) back.list, (int) desc.list );
	EXPECT_EQ( back.stripLength, desc.stripLength ); EXPECT_EQ( back.clip, desc.clip );
	EXPECT_EQ( back.gouraud, desc.gouraud ); EXPECT_EQ( back.offset, desc.offset ); EXPECT_EQ( back.modifier, desc.modifier );
	EXPECT_EQ( (int) back.depth, (int) desc.depth ); EXPECT_EQ( back.depthWrite, desc.depthWrite ); EXPECT_EQ( (int) back.cull, (int) desc.cull );
	EXPECT_EQ( (int) back.source, (int) desc.source ); EXPECT_EQ( (int) back.destination, (int) desc.destination );
	EXPECT_EQ( back.sourceAccumulator, desc.sourceAccumulator ); EXPECT_EQ( back.destinationAccumulator, desc.destinationAccumulator );
	EXPECT_EQ( (int) back.fog, (int) desc.fog ); EXPECT_EQ( back.colorClamp, desc.colorClamp ); EXPECT_EQ( back.alpha, desc.alpha );
	const auto& u = back.texture;
	EXPECT_TRUE( u.enabled );
	EXPECT_EQ( u.layout.address, t.layout.address ); EXPECT_EQ( u.layout.width, t.layout.width ); EXPECT_EQ( u.layout.height, t.layout.height );
	EXPECT_EQ( (int) u.layout.pixel, (int) t.layout.pixel );
	EXPECT_EQ( u.layout.twiddled, t.layout.twiddled ); EXPECT_EQ( u.layout.vq, t.layout.vq ); EXPECT_EQ( u.layout.mipmap, t.layout.mipmap ); EXPECT_EQ( u.layout.stride, t.layout.stride );
	EXPECT_EQ( (int) u.shading, (int) t.shading ); EXPECT_EQ( (int) u.filter, (int) t.filter );
	EXPECT_EQ( u.ignoreAlpha, t.ignoreAlpha ); EXPECT_EQ( u.clampU, t.clampU ); EXPECT_EQ( u.clampV, t.clampV ); EXPECT_EQ( u.flipU, t.flipU ); EXPECT_EQ( u.flipV, t.flipV );
	EXPECT_EQ( u.mipBias, t.mipBias ); EXPECT_EQ( u.supersample, t.supersample );
})

// the words of KallistiOS's default coloured opaque polygon (pvr_poly_cxt_col: gouraud, culling CCW, depth GEQUAL, blend one/zero, no fog)
TEST(PVR_HeaderWordsAreTheHardwares, {
	ext::pvr::HeaderDesc desc;
	desc.cull = ext::pvr::Cull::CCW;
	auto h = ext::pvr::compile( desc );
	EXPECT_EQ( h.cmd, 0x80840002u ); // polygon, group, strip length 2, opaque, gouraud
	EXPECT_EQ( h.mode1, 0xD0000000u ); // GEQUAL, CCW, depth written
	EXPECT_EQ( h.mode2, 0x20800000u ); // one, zero, fog off
	EXPECT_EQ( h.mode3, 0u );

	// textured: a 64 x 32 RGB565 twiddled texture at 0x8000, bilinear, modulated
	desc.texture.enabled = true;
	desc.texture.layout = { 0x8000, 64, 32, ext::pvr::Pixel::RGB565 };
	h = ext::pvr::compile( desc );
	EXPECT_EQ( h.cmd, 0x8084000Au );
	EXPECT_EQ( h.mode1, 0xD2000000u );
	EXPECT_EQ( h.mode2, 0x20800000u | ( 1u << 13 ) | ( 4u << 8 ) | ( 1u << 6 ) | ( 3u << 3 ) | 2u );
	EXPECT_EQ( h.mode3, ( 1u << 27 ) | ( 0x8000u >> 3 ) );
})

#if LIMEN_USE_DC_TEXCONV
// the same twiddled order as texconv's, which writes the .dtex files the Dreamcast reads
TEST(PVR_TwiddledOrderMatchesTexconv, {
	const uint32_t sizes[][2] = { { 8, 8 }, { 16, 8 }, { 8, 32 }, { 64, 64 }, { 128, 32 }, { 32, 256 } };
	for ( auto& size : sizes ) {
		const uint32_t w = size[0], h = size[1];
		Twiddler twiddler( w, h );
		int wrong = 0;
		for ( uint32_t i = 0; i < w * h; ++i ) {
			const uint32_t source = twiddler.index( i ); // the texel the i-th twiddled one is
			if ( ext::pvr::twiddled( source % w, source / w, w, h ) != i ) ++wrong;
		}
		EXPECT_EQ( wrong, 0 );
	}
})
#endif

// RGBA8 into each 16-bit format and back: what the format can hold comes back exactly, the rest to its nearest step
TEST(PVR_TexelsConvertAndUnpack, {
	const uint32_t w = 16, h = 8;
	limen::stl::vector<uint8_t> rgba( w * h * 4 );
	for ( uint32_t i = 0; i < rgba.size(); ++i ) rgba[i] = (uint8_t) ( i * 37 + 11 );
	const ext::pvr::Pixel pixels[] = { ext::pvr::Pixel::ARGB1555, ext::pvr::Pixel::RGB565, ext::pvr::Pixel::ARGB4444 };
	for ( auto pixel : pixels ) {
		limen::stl::vector<uint16_t> twiddled( w * h ), linear( w * h );
		ext::pvr::convert( rgba.data(), w, h, pixel, true, twiddled.data() );
		ext::pvr::convert( rgba.data(), w, h, pixel, false, linear.data() );
		int worst = 0;
		for ( uint32_t y = 0; y < h; ++y ) for ( uint32_t x = 0; x < w; ++x ) {
			EXPECT_EQ( twiddled[ext::pvr::twiddled( x, y, w, h )], linear[y * w + x] );
			uint8_t back[4];
			ext::pvr::unpack( linear[y * w + x], pixel, back );
			const uint8_t* p = &rgba[( y * w + x ) * 4];
			for ( int c = 0; c < 3; ++c ) worst = std::max( worst, std::abs( (int) back[c] - (int) p[c] ) );
			if ( pixel == ext::pvr::Pixel::ARGB4444 ) worst = std::max( worst, std::abs( (int) back[3] - (int) p[3] ) );
			if ( pixel == ext::pvr::Pixel::ARGB1555 ) EXPECT_EQ( back[3], p[3] >= 128 ? 255 : 0 );
			if ( pixel == ext::pvr::Pixel::RGB565 ) EXPECT_EQ( back[3], 255 );
		}
		EXPECT_LE( worst, pixel == ext::pvr::Pixel::ARGB4444 ? 9 : 5 ); // half a step: 17/2 (4 bits), 255/31/2 (5 bits)
	}
	uint8_t white[4];
	ext::pvr::unpack( 0xFFFF, ext::pvr::Pixel::ARGB4444, white );
	EXPECT_TRUE( white[0] == 255 && white[1] == 255 && white[2] == 255 && white[3] == 255 );
	EXPECT_EQ( ext::pvr::argb( 1.0f, 0.5f, 0.0f, 1.0f ), 0xFFFF8000u );
	EXPECT_EQ( ext::pvr::argb( 2.0f, -1.0f, 0.0f, 0.0f ), 0x00FF0000u );
})

// the fog's density (a 1.7 mantissa over a signed exponent) and its table: an entry for each sixteenth of each power of two of 1/w times the density,
// read from its high byte at its start to its low byte at its end; a table built from a fog reads back as that fog at each depth
TEST(PVR_FogTableReadsAsTheHardware, {
	using ext::pvr::FogTable;
	EXPECT_EQ( FogTable::densityOf( 1.0f ), 0x8000u );
	EXPECT_EQ( FogTable::densityOf( 100.0f ), 0xC806u ); // 1.5625 x 2^6
	EXPECT_EQ( FogTable::densityOf( 0.375f ), 0xC0FEu ); // 1.5 x 2^-2
	FogTable fog;
	fog.density = FogTable::densityOf( 100.0f );
	EXPECT_EQ( fog.scale(), 100.0f );
	for ( uint32_t i = 0; i < 128; ++i ) fog.table[i] = (uint16_t) ( ( i << 8 ) | ( i + 1 ) );
	EXPECT_EQ( fog.at( 0.5f, 1.0f ), 0 ); // (past the farthest: the farthest)
	EXPECT_EQ( fog.at( 1.0f, 1.0f ), 0 );
	EXPECT_EQ( fog.at( 2.0f, 1.0f ), 16 );
	EXPECT_EQ( fog.at( 3.0f, 1.0f ), 24 ); // 2 x ( 1 + 8 / 16 )
	EXPECT_EQ( fog.at( 2.0625f, 1.0f ), 17 ); // half way through entry 16, rounded
	EXPECT_EQ( fog.at( 1000.0f, 1.0f ), 128 ); // (nearer than the nearest: the end of the last)

	fog.make( 100.0f, []( float depth ) { return depth / 100.0f; } );
	EXPECT_EQ( fog.density, FogTable::densityOf( 100.0f ) );
	int worst = 0;
	for ( float depth = 0.5f; depth <= 200.0f; depth *= 1.1f ) {
		const int expected = (int) ( std::min( 1.0f, depth / 100.0f ) * 255.0f + 0.5f );
		worst = std::max( worst, std::abs( (int) fog.at( 1.0f / depth, fog.scale() ) - expected ) );
	}
	EXPECT_LE( worst, 2 );
})

#if !LIMEN_ENV_DREAMCAST
// video memory: 32-byte places, first fit, neighbours merged when let go, written at its offset (the PC's arena)
TEST(PVR_VideoMemoryArena, {
	ext::pvr::vram::initialize();
	const size_t whole = ext::pvr::vram::available();
	EXPECT_EQ( whole, ext::pvr::vram::SIZE );
	const uint32_t a = ext::pvr::vram::allocate( 100 ), b = ext::pvr::vram::allocate( 64 ), c = ext::pvr::vram::allocate( 32 );
	EXPECT_EQ( a % 32, 0u ); EXPECT_EQ( b, a + 128 ); EXPECT_EQ( c, b + 64 );
	const uint16_t texels[4] = { 1, 2, 3, 4 };
	ext::pvr::vram::write( b, texels, sizeof( texels ) );
	EXPECT_EQ( memcmp( ext::pvr::vram::memory() + b, texels, sizeof( texels ) ), 0 );

	ext::pvr::vram::release( b );
	EXPECT_EQ( ext::pvr::vram::allocate( 64 ), b ); // its hole, first
	ext::pvr::vram::release( a ); ext::pvr::vram::release( b ); ext::pvr::vram::release( c );
	EXPECT_EQ( ext::pvr::vram::available(), whole );
	EXPECT_EQ( ext::pvr::vram::allocate( whole ), a ); // all merged back into one
	EXPECT_EQ( ext::pvr::vram::allocate( 32 ), ext::pvr::vram::NONE );
	ext::pvr::vram::destroy();
})
#endif

#if !LIMEN_ENV_DREAMCAST
#include <limen/ext/pvr/reference.h>

namespace {
	ext::pvr::Vertex corner( float x, float y, float z, uint32_t argb, float u, float v, bool last ) {
		ext::pvr::Vertex k;
		k.flags = ext::pvr::pcw::VERTEX | ( last ? ext::pvr::pcw::END_OF_STRIP : 0 );
		k.x = x; k.y = y; k.z = z; k.u = u; k.v = v; k.argb = argb;
		return k;
	}
	// a rectangle as a strip of four (top left, top right, bottom left, bottom right: both triangles clockwise on the screen), its UVs 0 to 1
	void rectangle( ext::pvr::Frame& frame, const ext::pvr::HeaderDesc& desc, float x0, float y0, float x1, float y1, float z, uint32_t argb ) {
		frame.add( desc.list, ext::pvr::compile( desc ) );
		frame.add( desc.list, corner( x0, y0, z, argb, 0, 0, false ) );
		frame.add( desc.list, corner( x1, y0, z, argb, 1, 0, false ) );
		frame.add( desc.list, corner( x0, y1, z, argb, 0, 1, false ) );
		frame.add( desc.list, corner( x1, y1, z, argb, 1, 1, true ) );
	}
	int count( const limen::raster::Buffer<uint32_t>& image, uint32_t argb ) { return (int) std::count( image.data.begin(), image.data.end(), argb ); }
	ext::pvr::Frame small() { ext::pvr::Frame frame; frame.width = 64; frame.height = 64; return frame; }
	int channel( uint32_t argb, int shift ) { return ( argb >> shift ) & 255; }
}

// table fog takes a pixel toward the table's colour by the table at its 1/w, vertex fog toward the vertex fog's colour by its offset colour's alpha
TEST(PVRReference_FogsByTableAndByVertex, {
	auto frame = small();
	frame.fog.color = 0xFF0000FF; frame.fog.vertexColor = 0xFFFFFFFF;
	frame.fog.make( 10.0f, []( float depth ) { return depth > 4.0f ? 1.0f : 0.0f; } );
	ext::pvr::HeaderDesc table;
	table.fog = ext::pvr::Fog::TABLE;
	rectangle( frame, table, 0, 0, 20, 20, 1.0f / 2.0f, 0xFFFF0000 ); // 2 away: none
	rectangle( frame, table, 20, 0, 40, 20, 1.0f / 8.0f, 0xFFFF0000 ); // 8 away: all of it
	ext::pvr::HeaderDesc vertex;
	vertex.fog = ext::pvr::Fog::VERTEX; vertex.offset = true;
	frame.add( vertex.list, ext::pvr::compile( vertex ) );
	const float box[4][2] = { { 40, 0 }, { 60, 0 }, { 40, 20 }, { 60, 20 } };
	for ( int k = 0; k < 4; ++k ) {
		auto v = corner( box[k][0], box[k][1], 0.5f, 0xFFFF0000, 0, 0, k == 3 );
		v.oargb = 0x80000000; // (half way, nothing added)
		frame.add( vertex.list, v );
	}
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, NULL, image );
	EXPECT_EQ( image.at( 10, 10 ), 0xFFFF0000u );
	EXPECT_EQ( image.at( 30, 10 ), 0xFF0000FFu );
	EXPECT_EQ( image.at( 50, 10 ), 0xFFFF8080u );
})

// a modifier volume darkens what was drawn with `modifier` inside it, by the shadow scale: a closed box (in the screen's x, y and 1/w) round part of a surface;
// the same where the surface has no `modifier`, and a box wholly behind the surface, change nothing
TEST(PVRReference_ModifierVolumesShadowWhatIsInside, {
	auto frame = small();
	frame.shadows = true; frame.shadowScale = 128;
	ext::pvr::HeaderDesc shaded;
	shaded.modifier = true;
	rectangle( frame, shaded, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF );
	ext::pvr::HeaderDesc plain;
	rectangle( frame, plain, 0, 32, 64, 64, 0.5f, 0xFFFFFFFF );
	auto triangle = []( float ax, float ay, float az, float bx, float by, float bz, float cx, float cy, float cz ) {
		ext::pvr::VolumeTriangle t;
		t.a[0] = ax; t.a[1] = ay; t.a[2] = az; t.b[0] = bx; t.b[1] = by; t.b[2] = bz; t.c[0] = cx; t.c[1] = cy; t.c[2] = cz;
		return t;
	};
	// a box's faces with area on the screen: its near and far quads (its sides are edge-on)
	auto box = [&]( float x0, float x1, float near, float far ) {
		const ext::pvr::VolumeTriangle faces[4] = {
			triangle( x0, 0, near, x1, 0, near, x0, 64, near ), triangle( x1, 0, near, x1, 64, near, x0, 64, near ),
			triangle( x0, 0, far, x1, 0, far, x0, 64, far ), triangle( x1, 0, far, x1, 64, far, x0, 64, far ),
		};
		frame.add( ext::pvr::List::OP_MODIFIER, ext::pvr::compileVolume( ext::pvr::List::OP_MODIFIER, ext::pvr::Volume::OTHER ) );
		for ( int k = 0; k < 3; ++k ) frame.add( ext::pvr::List::OP_MODIFIER, faces[k] );
		frame.add( ext::pvr::List::OP_MODIFIER, ext::pvr::compileVolume( ext::pvr::List::OP_MODIFIER, ext::pvr::Volume::INCLUDE_LAST ) );
		frame.add( ext::pvr::List::OP_MODIFIER, faces[3] );
	};
	box( 10, 30, 0.75f, 0.25f ); // round the surface (1/w 0.5)
	box( 40, 60, 0.2f, 0.1f ); // behind it
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, NULL, image );
	EXPECT_EQ( image.at( 20, 10 ), 0xFF808080u );
	EXPECT_EQ( image.at( 20, 40 ), 0xFFFFFFFFu );
	EXPECT_EQ( image.at( 50, 10 ), 0xFFFFFFFFu );
	EXPECT_EQ( image.at( 5, 10 ), 0xFFFFFFFFu );
	EXPECT_EQ( (int) ext::pvr::volumeOf( ext::pvr::compileVolume( ext::pvr::List::OP_MODIFIER, ext::pvr::Volume::INCLUDE_LAST ) ), (int) ext::pvr::Volume::INCLUDE_LAST );
})

// a strip of an opaque rectangle covers its pixels and nothing else
TEST(PVRReference_OpaqueStripFillsItsRectangle, {
	auto frame = small();
	ext::pvr::HeaderDesc desc;
	rectangle( frame, desc, 10, 5, 30, 25, 0.5f, 0xFFFF0000 );
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, NULL, image );
	EXPECT_EQ( count( image, 0xFFFF0000 ), 400 );
	EXPECT_EQ( image.at( 10, 5 ), 0xFFFF0000u ); EXPECT_EQ( image.at( 29, 24 ), 0xFFFF0000u );
	EXPECT_EQ( image.at( 30, 24 ), 0xFF000000u ); EXPECT_EQ( image.at( 9, 5 ), 0xFF000000u );
})

// the nearer one (the larger 1/w) is kept whichever is sent first
TEST(PVRReference_DepthKeepsTheNearer, {
	for ( int flip = 0; flip < 2; ++flip ) {
		auto frame = small();
		ext::pvr::HeaderDesc desc;
		if ( flip ) { rectangle( frame, desc, 0, 0, 32, 32, 0.1f, 0xFF0000FF ); rectangle( frame, desc, 16, 16, 48, 48, 0.5f, 0xFFFF0000 ); }
		else { rectangle( frame, desc, 16, 16, 48, 48, 0.5f, 0xFFFF0000 ); rectangle( frame, desc, 0, 0, 32, 32, 0.1f, 0xFF0000FF ); }
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( image.at( 20, 20 ), 0xFFFF0000u );
		EXPECT_EQ( image.at( 5, 5 ), 0xFF0000FFu );
		EXPECT_EQ( count( image, 0xFFFF0000 ), 32 * 32 );
	}
})

// a strip winds one way: its every other triangle is turned, so culling takes all of it or none
TEST(PVRReference_CullsAStripAsItWinds, {
	for ( int cull = 0; cull < 2; ++cull ) {
		auto frame = small();
		ext::pvr::HeaderDesc desc;
		desc.cull = cull ? ext::pvr::Cull::CW : ext::pvr::Cull::CCW;
		rectangle( frame, desc, 10, 10, 30, 30, 0.5f, 0xFF00FF00 );
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( count( image, 0xFF00FF00 ), cull ? 0 : 400 );
	}
})

// a twiddled texture in video memory, nearest: each 8 x 8 pixels of a 64 x 64 rectangle is one texel of an 8 x 8 texture
TEST(PVRReference_ReadsTwiddledTextures, {
	ext::pvr::vram::initialize();
	limen::stl::vector<uint8_t> rgba( 8 * 8 * 4 );
	for ( uint32_t y = 0; y < 8; ++y ) for ( uint32_t x = 0; x < 8; ++x ) { uint8_t* p = &rgba[( y * 8 + x ) * 4]; p[0] = x * 32; p[1] = y * 32; p[2] = 128; p[3] = 255; }
	limen::stl::vector<uint16_t> texels( 64 );
	ext::pvr::convert( rgba.data(), 8, 8, ext::pvr::Pixel::RGB565, true, texels.data() );
	const uint32_t at = ext::pvr::vram::allocate( 128 );
	ext::pvr::vram::write( at, texels.data(), 128 );

	auto frame = small();
	ext::pvr::HeaderDesc desc;
	desc.texture.enabled = true;
	desc.texture.layout = { at, 8, 8, ext::pvr::Pixel::RGB565 };
	desc.texture.filter = ext::pvr::Filter::NEAREST;
	desc.texture.shading = ext::pvr::Shading::REPLACE;
	rectangle( frame, desc, 0, 0, 64, 64, 0.5f, 0xFFFFFFFF );
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
	int wrong = 0;
	for ( uint32_t y = 0; y < 64; ++y ) for ( uint32_t x = 0; x < 64; ++x ) {
		uint8_t expected[4];
		ext::pvr::unpack( texels[ext::pvr::twiddled( x / 8, y / 8, 8, 8 )], ext::pvr::Pixel::RGB565, expected );
		const uint32_t pixel = image.at( x, y );
		if ( channel( pixel, 16 ) != expected[0] || channel( pixel, 8 ) != expected[1] || channel( pixel, 0 ) != expected[2] ) ++wrong;
	}
	EXPECT_EQ( wrong, 0 );
	ext::pvr::vram::destroy();
})

// a VQ texture: a codebook of 2 x 2 texel entries (twiddled within), a byte for each 2 x 2 (twiddled)
TEST(PVRReference_ReadsVQTextures, {
	ext::pvr::vram::initialize();
	limen::stl::vector<uint8_t> bytes( 2048 + 16, 0 );
	uint16_t* codebook = (uint16_t*) bytes.data();
	for ( int e = 0; e < 16; ++e ) for ( int k = 0; k < 4; ++k ) codebook[e * 4 + k] = (uint16_t) ( ( e << 11 ) | ( k << 5 ) | 31 ); // RGB565: red the entry, green the texel in it
	for ( uint32_t by = 0; by < 4; ++by ) for ( uint32_t bx = 0; bx < 4; ++bx ) bytes[2048 + ext::pvr::twiddled( bx, by, 4, 4 )] = (uint8_t) ( by * 4 + bx );
	const uint32_t at = ext::pvr::vram::allocate( bytes.size() );
	ext::pvr::vram::write( at, bytes.data(), bytes.size() );

	auto frame = small();
	ext::pvr::HeaderDesc desc;
	desc.texture.enabled = true;
	desc.texture.layout = { at, 8, 8, ext::pvr::Pixel::RGB565, true, true };
	desc.texture.filter = ext::pvr::Filter::NEAREST;
	desc.texture.shading = ext::pvr::Shading::REPLACE;
	rectangle( frame, desc, 0, 0, 64, 64, 0.5f, 0xFFFFFFFF );
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
	int wrong = 0;
	for ( uint32_t y = 0; y < 64; ++y ) for ( uint32_t x = 0; x < 64; ++x ) {
		const uint32_t tx = x / 8, ty = y / 8;
		uint8_t expected[4];
		ext::pvr::unpack( codebook[( ( ty / 2 ) * 4 + tx / 2 ) * 4 + ( ( tx & 1 ) << 1 | ( ty & 1 ) )], ext::pvr::Pixel::RGB565, expected );
		const uint32_t pixel = image.at( x, y );
		if ( channel( pixel, 16 ) != expected[0] || channel( pixel, 8 ) != expected[1] ) ++wrong;
	}
	EXPECT_EQ( wrong, 0 );
	ext::pvr::vram::destroy();
})

// a mipmapped texture is read at the level a pixel spans: 16 x 16 on 16 pixels its top, on 4 pixels its level 2 (4 x 4)
TEST(PVRReference_ReadsTheLevelAPixelSpans, {
	ext::pvr::vram::initialize();
	// VQ, mipmapped: the codebook (entry k all one colour, red k), then each level's indices smallest first (1 x 1: a byte; then a byte for each 2 x 2), each level's naming its own entry
	limen::stl::vector<uint8_t> bytes( 2048, 0 );
	uint16_t* codebook = (uint16_t*) bytes.data();
	for ( int e = 0; e < 5; ++e ) for ( int k = 0; k < 4; ++k ) codebook[e * 4 + k] = (uint16_t) ( ( e * 6 ) << 11 ); // RGB565: red 0, 6, 12, 18, 24 (of 31)
	const uint32_t sizes[5] = { 1, 2, 4, 8, 16 };
	for ( int i = 0; i < 5; ++i ) {
		const uint8_t level = (uint8_t) ( 4 - i ); // (16 is level 0)
		const size_t count = sizes[i] == 1 ? 1 : ( sizes[i] / 2 ) * ( sizes[i] / 2 );
		bytes.insert( bytes.end(), count, level );
	}
	while ( bytes.size() % 32 ) bytes.push_back( 0 );
	const uint32_t at = ext::pvr::vram::allocate( bytes.size() );
	ext::pvr::vram::write( at, bytes.data(), bytes.size() );

	for ( int side : { 16, 4 } ) {
		auto frame = small();
		ext::pvr::HeaderDesc desc;
		desc.texture.enabled = true;
		desc.texture.layout = { at, 16, 16, ext::pvr::Pixel::RGB565, true, true, true };
		desc.texture.filter = ext::pvr::Filter::NEAREST;
		desc.texture.shading = ext::pvr::Shading::REPLACE;
		rectangle( frame, desc, 8, 8, 8 + side, 8 + side, 0.5f, 0xFFFFFFFF );
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
		uint8_t expected[4];
		ext::pvr::unpack( (uint16_t) ( ( ( side == 16 ? 0 : 2 ) * 6 ) << 11 ), ext::pvr::Pixel::RGB565, expected ); // (entry k's: the codebook's place in bytes moved as the levels went in)
		EXPECT_EQ( channel( image.at( 8 + side / 2, 8 + side / 2 ), 16 ), (int) expected[0] );
	}
	ext::pvr::vram::destroy();
})

// translucent: half red over blue is half of each; sorted for each pixel, the order sent does not matter
TEST(PVRReference_BlendsAndSortsTranslucent, {
	auto draw = []( bool nearFirst, bool autosort ) {
		auto frame = small();
		frame.autosort = autosort;
		ext::pvr::HeaderDesc opaque;
		rectangle( frame, opaque, 0, 0, 64, 64, 0.01f, 0xFF0000FF );
		ext::pvr::HeaderDesc glass;
		glass.list = ext::pvr::List::TR;
		glass.alpha = true;
		glass.source = ext::pvr::Blend::SOURCE_ALPHA; glass.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		if ( nearFirst ) { rectangle( frame, glass, 0, 0, 32, 64, 0.5f, 0x80FF0000 ); rectangle( frame, glass, 0, 0, 64, 32, 0.25f, 0x8000FF00 ); }
		else { rectangle( frame, glass, 0, 0, 64, 32, 0.25f, 0x8000FF00 ); rectangle( frame, glass, 0, 0, 32, 64, 0.5f, 0x80FF0000 ); }
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		return image;
	};
	auto image = draw( false, true );
	const uint32_t half = image.at( 10, 50 ); // red over blue
	EXPECT_NEAR( channel( half, 16 ), 128, 1 ); EXPECT_EQ( channel( half, 8 ), 0 ); EXPECT_NEAR( channel( half, 0 ), 127, 1 );
	const uint32_t both = image.at( 10, 10 ); // red (near) over green over blue
	EXPECT_NEAR( channel( both, 16 ), 128, 1 ); EXPECT_NEAR( channel( both, 8 ), 64, 1 ); EXPECT_NEAR( channel( both, 0 ), 64, 1 );
	EXPECT_TRUE( draw( true, true ).data == image.data );
	EXPECT_FALSE( draw( true, false ).data == image.data ); // as sent: green ends up over red
	EXPECT_TRUE( draw( false, false ).data == image.data );
})

// punch-through: a pixel whose alpha is under the reference is not drawn
TEST(PVRReference_PunchThroughDropsUnderTheReference, {
	for ( int above = 0; above < 2; ++above ) {
		auto frame = small();
		frame.punchThrough = 128;
		ext::pvr::HeaderDesc desc;
		desc.list = ext::pvr::List::PT;
		desc.alpha = true;
		desc.source = ext::pvr::Blend::SOURCE_ALPHA; desc.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		rectangle( frame, desc, 0, 0, 64, 64, 0.5f, above ? 0xFFFFFFFF : 0x40FFFFFF );
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, NULL, image );
		EXPECT_EQ( count( image, 0xFFFFFFFF ), above ? 64 * 64 : 0 );
	}
})

// what the punch-through test reads is the texel's alpha times the vertices', as the console's: ((t + 1) x (a + 1)) >> 8 over the reference; a texel of
// 221 (a 4444 nibble of 13) at a vertex alpha of 128 is 111, drawn at a reference of 110 and not at 111 (its float product, 0.435, is 111 too: drawn
// there by a test of at least); at a vertex alpha of 255, the texel's alpha at least the reference
TEST(PVRReference_PunchThroughTestsTheTexelTimesTheVertex, {
	ext::pvr::vram::initialize();
	limen::stl::vector<uint8_t> rgba( 8 * 8 * 4, 255 );
	for ( size_t i = 3; i < rgba.size(); i += 4 ) rgba[i] = 221;
	limen::stl::vector<uint16_t> texels( 64 );
	ext::pvr::convert( rgba.data(), 8, 8, ext::pvr::Pixel::ARGB4444, true, texels.data() );
	const uint32_t at = ext::pvr::vram::allocate( 128 );
	ext::pvr::vram::write( at, texels.data(), 128 );
	const struct { uint32_t vertex; uint8_t reference; bool drawn; } cases[] = { { 0x80FFFFFF, 110, true }, { 0x80FFFFFF, 111, false }, { 0xFFFFFFFF, 221, true }, { 0xFFFFFFFF, 222, false } };
	for ( const auto& c : cases ) {
		auto frame = small();
		frame.punchThrough = c.reference;
		ext::pvr::HeaderDesc desc;
		desc.list = ext::pvr::List::PT;
		desc.alpha = true;
		desc.source = ext::pvr::Blend::SOURCE_ALPHA; desc.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		desc.texture.enabled = true;
		desc.texture.layout = { at, 8, 8, ext::pvr::Pixel::ARGB4444 };
		desc.texture.filter = ext::pvr::Filter::NEAREST;
		desc.texture.shading = ext::pvr::Shading::MODULATE_ALPHA;
		rectangle( frame, desc, 0, 0, 64, 64, 0.5f, c.vertex );
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
		EXPECT_EQ( count( image, frame.background ), c.drawn ? 0 : 64 * 64 );
	}
	ext::pvr::vram::destroy();
})
// world text through the backend: an atlas's signed distances cut into its outline (black) and its fill (its colour), on the screen whatever is behind
#include "backend.h"
#include <limen/engine/graph/graph.h>
#include <limen/engine/light/behavior.h>
#include <functional>
namespace {
	// how many triangles of no area (under 0.01 px²) a list's strips have: one draws a bright line on the console
	size_t flatTriangles( const ext::pvr::ParameterList& sent ) {
		size_t flat = 0;
		limen::stl::vector<pod::Vector2f> run;
		for ( size_t k = 0; k < sent.size(); ++k ) {
			const uint32_t* w = sent[k].words;
			if ( ( w[0] & ext::pvr::pcw::TYPE_MASK ) != ext::pvr::pcw::VERTEX ) { run.clear(); continue; }
			pod::Vector2f at;
			memcpy( &at.x, &w[1], 4 ); memcpy( &at.y, &w[2], 4 );
			run.push_back( at );
			if ( run.size() >= 3 ) {
				const auto& p = run[run.size() - 3]; const auto& q = run[run.size() - 2]; const auto& r = run.back();
				if ( std::fabs( ( q.x - p.x ) * ( r.y - p.y ) - ( q.y - p.y ) * ( r.x - p.x ) ) < 0.01f ) ++flat;
			}
			if ( w[0] & ext::pvr::pcw::END_OF_STRIP ) run.clear();
		}
		return flat;
	}
	size_t drawn( const limen::raster::Buffer<uint32_t>& image, uint32_t background ) { return image.data.size() - (size_t) std::count( image.data.begin(), image.data.end(), background ); }
}
TEST(PVRBackend_WorldTextOutlinesAndFills, {
	ext::pvr::vram::initialize();
	auto& s = ext::pvr::state();
	// 16 x 16: the middle 8 x 8 inside (1), a ring of 2 past the outline's edge only (0.4), nothing outside
	limen::stl::vector<uint8_t> rgba( 16 * 16 * 4, 0 );
	for ( int y = 0; y < 16; ++y ) for ( int x = 0; x < 16; ++x ) {
		const int d = std::max( std::abs( x * 2 + 1 - 16 ), std::abs( y * 2 + 1 - 16 ) ) / 2; // (rings from the middle)
		const uint8_t a = d < 4 ? 255 : d < 6 ? 102 : 0;
		uint8_t* p = &rgba[( y * 16 + x ) * 4]; p[0] = p[1] = p[2] = a; p[3] = a;
	}
	pod::Image atlas; limen::image::load( atlas, rgba, { 16, 16 }, 8, 4 );
	limen::renderer::TextureDesc desc; desc.usage = limen::renderer::TextureUsage::COVERAGE; desc.filter = limen::renderer::TextureFilter::NEAREST;
	const auto id = ext::pvr::createTexture( atlas, desc );

	limen::renderer::WorldGlyph g;
	g.anchor = { 0, 0, 1.5f }; g.box = { -0.5f, -0.5f, 1.0f, 1.0f }; g.uv = { 0, 0, 1, 1 }; g.color = { 1, 0, 0, 1 }; g.depth = false;
	s.worldText.glyphs = { g }; s.worldText.atlas = id;
	s.worldText.view = limen::matrix::identity(); s.worldText.projection = limen::matrix::perspective( 1.5707963f, 1.0f, 0.1f, 0.0f );

	ext::pvr::Frame frame;
	ext::pvr::begin( s, frame );
	frame.width = 64; frame.height = 64;
	ext::pvr::encodeWorld( s, NULL, frame );
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
	int red = 0, black = 0, background = 0;
	for ( int x = 0; x < 64; ++x ) {
		const uint32_t pixel = image.at( x, 32 );
		if ( pixel == 0xFFFF0000 ) ++red; else if ( pixel == 0xFF000000 && ( x > 10 && x < 54 ) ) ++black; else if ( pixel == frame.background ) ++background;
	}
	EXPECT_EQ( image.at( 32, 32 ), 0xFFFF0000u ); // (its fill)
	EXPECT_GT( red, 6 );
	EXPECT_GT( black, 2 ); // (its outline either side)
	EXPECT_GT( background, 20 );
	ext::pvr::releaseAll();
	ext::pvr::vram::destroy();
})

namespace {
	pod::Image solid( uint8_t r, uint8_t g, uint8_t b ) {
		limen::stl::vector<uint8_t> rgba( 8 * 8 * 4, 255 );
		for ( size_t i = 0; i < rgba.size(); i += 4 ) { rgba[i] = r; rgba[i + 1] = g; rgba[i + 2] = b; }
		pod::Image image; limen::image::load( image, rgba, { 8, 8 }, 8, 4 );
		return image;
	}
	// the middle of a frame of a quad 2 m ahead of the eye, its UVs across it, drawn with a white material whose base colour is `albedo` (a scene's images)
	uint32_t quadMiddle( const limen::stl::vector<limen::renderer::TextureId>& images, int32_t albedo ) {
		auto& s = ext::pvr::state();
		const auto scene = ext::pvr::createScene();
		ext::pvr::setImages( scene, images, {}, -1 );
		limen::stl::vector<pod::Texture> textures( images.size() );
		for ( size_t i = 0; i < textures.size(); ++i ) textures[i].index = (int32_t) i;
		pod::Material material;
		material.colorBase = { 1, 1, 1, 1 };
		material.indexAlbedo = albedo;
		pod::Instance instance;
		pod::Instance::Object object;
		object.model = object.previous = limen::matrix::identity(); object.color = { 1, 1, 1, 1 };
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::TEXTURES, textures.data(), textures.size() * sizeof( pod::Texture ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::MATERIALS, &material, sizeof( material ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::INSTANCES, &instance, sizeof( instance ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::OBJECTS, &object, sizeof( object ), {} );
		limen::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<pod::Vertex_3F2F, uint32_t>();
		const limen::stl::vector<pod::Vertex_3F2F> corners = { { { -1, -1, 2 }, { 0, 0 } }, { { 1, -1, 2 }, { 1, 0 } }, { { 1, 1, 2 }, { 1, 1 } }, { { -1, 1, 2 }, { 0, 1 } } };
		mesh.insertVertices<pod::Vertex_3F2F>( corners );
		mesh.insertIndices<uint32_t>( limen::stl::vector<uint32_t>{ 0, 1, 2, 0, 2, 3 } );
		pod::DrawCommand command = {};
		command.indices = 6; command.instances = 1; command.vertices = 4;
		mesh.insertIndirect( command );
		mesh.updateDescriptor();
		limen::renderer::DrawState state;
		state.cull = limen::renderer::Cull::NONE;
		const auto drawable = ext::pvr::addDrawable( scene, ext::pvr::registerMesh( mesh ), state );
		ext::pvr::updateDraws( drawable, &command, 1 );
		const auto view = ext::pvr::createView( {} );
		limen::renderer::Camera camera;
		camera.eyes[0].view = camera.sky[0] = limen::matrix::identity();
		camera.eyes[0].projection = limen::matrix::perspective( 1.5707963f, 1.0f, 0.1f, 0.0f );
		ext::pvr::setCamera( view, camera );
		ext::pvr::setScene( view, scene );
		ext::pvr::Frame frame;
		ext::pvr::begin( s, frame );
		frame.width = frame.height = 64;
		ext::pvr::encode( s, *s.views.get( view ), frame );
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::reference::draw( frame, ext::pvr::vram::memory(), image );
		ext::pvr::destroyView( view );
		ext::pvr::removeDrawable( drawable );
		ext::pvr::destroyScene( scene );
		return image.at( 32, 32 );
	}
}
// a data image (a mask, a normal map) is not kept: no video memory, no texels in main memory, drawn as no texture; a colour one is in video memory as it
// is made
TEST(PVRBackend_ADataImageIsNotKeptAndAColourOneIsInVideoMemoryAtOnce, {
	ext::pvr::vram::initialize();
	const auto held = ext::pvr::state().texels.now;
	limen::renderer::TextureDesc data;
	data.usage = limen::renderer::TextureUsage::DATA;
	const limen::stl::vector<limen::renderer::TextureId> images = { ext::pvr::createTexture( ::solid( 255, 0, 0 ), {} ), ext::pvr::createTexture( ::solid( 0, 255, 0 ), data ) };
	EXPECT_EQ( ext::pvr::vram::used(), (size_t) 128 ); // (the colour one, 8 x 8 at 16 bits, before any frame)
	EXPECT_EQ( ext::pvr::state().texels.now, held );
	EXPECT_EQ( ::quadMiddle( images, 0 ), 0xFFFF0000u );
	EXPECT_EQ( ::quadMiddle( images, 1 ), 0xFFFFFFFFu ); // (the material's white)
	EXPECT_EQ( ext::pvr::vram::used(), (size_t) 128 );
	ext::pvr::releaseAll();
	ext::pvr::vram::destroy();
})
// a material change that has a draw sample a data image as a colour makes its texture again as a colour one, in video memory then (the graph's path, as
// the editor's Materials tab applies a delta, through the renderer's table with the PVR's textures)
TEST(PVRBackend_AMaterialThatDrawsADataImageMakesItAColourTexture, {
	ext::pvr::vram::initialize();
	auto table = *limen::renderer::backend;
	table.createTexture = ext::pvr::createTexture; table.updateTexture = ext::pvr::updateTexture; table.destroyTexture = ext::pvr::destroyTexture;
	table.caps.dtex = false; // (the images as they are)
	const auto* live = limen::renderer::backend;
	limen::renderer::backend = &table;
	limen::graph::Resources resources;
	const char* names[] = { "albedo", "mask", "normal" };
	for ( int i = 0; i < 3; ++i ) { resources.images[names[i]].data = ::solid( i == 0 ? 255 : 0, i == 1 ? 255 : 0, i == 2 ? 255 : 0 ); resources.textures[names[i]].index = i; }
	auto& material = resources.materials["material"];
	material.indexAlbedo = 0; material.indexMask = 1; material.indexNormal = 2;
	limen::graph::useImages( resources );
	for ( auto& key : resources.images.keys ) { auto& entry = resources.images.map[key]; entry.texture = limen::renderer::createTexture( entry.data, entry.desc ); } // (as a graph is placed)
	const auto in = [&]( const char* name ) { const auto* t = ext::pvr::state().textures.get( resources.images.map[name].texture ); return t && t->memory != ext::pvr::vram::NONE; };
	EXPECT_TRUE( resources.images.map["mask"].desc.usage == limen::renderer::TextureUsage::DATA && resources.images.map["normal"].desc.usage == limen::renderer::TextureUsage::DATA );
	EXPECT_TRUE( in( "albedo" ) && !in( "mask" ) && !in( "normal" ) );
	EXPECT_EQ( ext::pvr::vram::used(), (size_t) 128 );
	limen::graph::Importer::Material delta;
	delta.albedo = "mask";
	limen::graph::applyMaterial( material, delta, resources );
	EXPECT_EQ( limen::graph::useImages( resources ), (size_t) 1 );
	EXPECT_TRUE( resources.images.map["mask"].desc.usage == limen::renderer::TextureUsage::COLOR );
	EXPECT_TRUE( in( "mask" ) && !in( "normal" ) );
	EXPECT_EQ( ext::pvr::vram::used(), (size_t) 256 );
	for ( auto& key : resources.images.keys ) limen::renderer::destroyTexture( resources.images.map[key].texture );
	limen::renderer::backend = live;
	ext::pvr::releaseAll();
	ext::pvr::vram::destroy();
})

#if LIMEN_USE_MESHOPT
#include <meshoptimizer.h>
#include <limen/ext/meshopt/meshopt.h>
// a draw's triangles sent as strips draw what they draw as a list: the ones facing away or off the screen dropped, the strips broken there
TEST(PVRBackend_StripsDrawWhatListsDraw, {
	// a grid past the screen's edges, folded so some of it faces away, coloured by place
	const int N = 13;
	limen::stl::vector<pod::Vector4f> clip;
	limen::stl::vector<uint32_t> colors, list;
	for ( int y = 0; y < N; ++y ) for ( int x = 0; x < N; ++x ) {
		const float fy = y / ( N - 1.0f ) * 2.4f - 1.2f;
		const float along = x / ( N - 1.0f ) * 2.4f - 1.2f;
		const float fx = along + 0.35f * std::sin( along * 6.0f ) + 0.2f * fy; // (folds over itself where the sine falls faster than it rises)
		const float w = 1.0f + 0.25f * std::cos( x * 0.9f ) * std::sin( y * 0.6f );
		clip.push_back( { fx * w, fy * w, 0.5f * w, w } );
		colors.push_back( ext::pvr::argb( x / ( N - 1.0f ), y / ( N - 1.0f ), 0.5f, 1.0f ) );
	}
	for ( int y = 0; y + 1 < N; ++y ) for ( int x = 0; x + 1 < N; ++x ) {
		const uint32_t i = y * N + x;
		list.insert( list.end(), { i, i + 1, i + N + 1, i, i + N + 1, i + (uint32_t) N } );
	}
	limen::stl::vector<uint32_t> ordered( list.size() ), strip( meshopt_stripifyBound( list.size() ) );
	meshopt_optimizeVertexCacheStrip( ordered.data(), list.data(), list.size(), clip.size() );
	strip.resize( meshopt_stripify( strip.data(), ordered.data(), ordered.size(), clip.size(), ~0u ) );
	// and an export's (a mesh's, ext::meshopt::stripify: every strip at an even place, so more ends between them)
	limen::Mesh mesh;
	mesh.bind<pod::Vertex_3F, uint32_t>();
	limen::stl::vector<pod::Vertex_3F> corners;
	for ( const auto& c : clip ) corners.push_back( { pod::Vector3f{ c.x, c.y, c.z } } );
	mesh.insertVertices<pod::Vertex_3F>( corners );
	mesh.insertIndices<uint32_t>( list );
	mesh.updateDescriptor();
	EXPECT_TRUE( ext::meshopt::stripify( mesh ) );
	const auto& bytes = mesh.getBuffer( mesh.index );
	const limen::stl::vector<uint32_t> exported( (const uint32_t*) bytes.data(), (const uint32_t*) bytes.data() + mesh.index.count );

	const ext::pvr::Cull culls[] = { ext::pvr::Cull::NONE, ext::pvr::Cull::CW, ext::pvr::Cull::CCW };
	const limen::stl::vector<uint32_t>* sources[] = { &strip, &exported };
	for ( auto cull : culls ) for ( const auto* strips : sources ) {
		ext::pvr::Frame asList, asStrips;
		asList.width = asStrips.width = asList.height = asStrips.height = 64;
		const size_t listed = ext::pvr::sendForTests( asList.lists[0], clip.data(), colors.data(), clip.size(), list.data(), list.size(), false, cull, 64, 64 );
		const size_t stripped = ext::pvr::sendForTests( asStrips.lists[0], clip.data(), colors.data(), clip.size(), strips->data(), strips->size(), true, cull, 64, 64 );
		limen::raster::Buffer<uint32_t> a, b;
		ext::pvr::reference::draw( asList, NULL, a );
		ext::pvr::reference::draw( asStrips, NULL, b );
		int differ = 0, drawn = 0;
		for ( size_t i = 0; i < a.data.size(); ++i ) {
			if ( a.data[i] != asList.background ) ++drawn;
			for ( int shift = 0; shift < 32; shift += 8 ) if ( std::abs( (int) ( ( a.data[i] >> shift ) & 255 ) - (int) ( ( b.data[i] >> shift ) & 255 ) ) > 1 ) { ++differ; break; }
		}
		EXPECT_EQ( differ, 0 );
		EXPECT_GT( drawn, 500 );
		EXPECT_LT( stripped, listed ); // (fewer vertices for the same triangles)
		// and none of no area sent: a strip led by its first vertex twice would send one
		EXPECT_EQ( flatTriangles( asList.lists[0] ) + flatTriangles( asStrips.lists[0] ), (size_t) 0 );
	}
})

// a scene's own lighting and shadows (its metadata's `pvr`) are its view's; a scene without them follows the settings, and a name that is none is not taken
TEST(PVRBackend_AScenesOwnModesAreItsViews, {
	using L = ext::pvr::settings::Lighting;
	using S = ext::pvr::settings::Shadows;
	limen::renderer::ViewDesc own, none, wrong;
	own.pvr = { "flat", "blob" };
	wrong.pvr.shadows = "fuzzy";
	const auto a = ext::pvr::createView( own );
	const auto b = ext::pvr::createView( none );
	const auto c = ext::pvr::createView( wrong );
	const auto* va = ext::pvr::state().views.get( a );
	const auto* vb = ext::pvr::state().views.get( b );
	const auto* vc = ext::pvr::state().views.get( c );
	EXPECT_TRUE( va && va->lightingMode() == L::FLAT && va->shadowsMode() == S::BLOB );
	EXPECT_TRUE( vb && vb->lightingMode() == ext::pvr::settings::lighting && vb->shadowsMode() == ext::pvr::settings::shadows );
	EXPECT_TRUE( vc && vc->shadowsMode() == ext::pvr::settings::shadows );
	for ( auto id : { a, b, c } ) ext::pvr::destroyView( id );
})

// a feed's view (ViewDesc::feed) has a texture of its own, a square as wide as its widest side, its rows as the PVR draws a frame into one (not
// twiddled), let go with it; a view of the window has none
TEST(PVRBackend_AFeedsViewHasATextureOfItsOwnLetGoWithIt, {
	ext::pvr::vram::initialize();
	limen::renderer::ViewDesc feed, window;
	feed.feed = { 256, 200 };
	const auto v = ext::pvr::createView( feed ), w = ext::pvr::createView( window );
	const auto id = ext::pvr::viewTexture( v );
	EXPECT_TRUE( id != 0 );
	EXPECT_EQ( ext::pvr::viewTexture( w ), (limen::renderer::TextureId) 0 );
	const auto* texture = ext::pvr::state().textures.get( id );
	EXPECT_TRUE( texture && texture->layout.width == 256 && texture->layout.height == 256 && !texture->layout.twiddled && texture->memory != ext::pvr::vram::NONE );
	ext::pvr::destroyView( v ); ext::pvr::destroyView( w );
	EXPECT_TRUE( ext::pvr::state().textures.get( id ) == NULL );
	ext::pvr::releaseAll();
	ext::pvr::vram::destroy();
})

namespace {
	// a whole scene through the backend: a white floor 12 m square, a red box 1 m above it (what moves: a caster), a sun straight down, and an eye above
	// and to the side looking at the box (the floor's two triangles reach behind it: cut at the near plane); drawn with the shadows given by the scene's
	// metadata, as the PC draws a frame (the shadow map first)
	pod::Matrix4f lookAt( const pod::Vector3f& eye, const pod::Vector3f& at ) {
		const pod::Vector3f z = limen::vector::normalize( at - eye ), x = limen::vector::normalize( limen::vector::cross( pod::Vector3f{ 0, 1, 0 }, z ) ), y = limen::vector::cross( z, x );
		pod::Matrix4f m = limen::matrix::identity();
		m[0] = x.x; m[4] = x.y; m[8] = x.z; m[12] = -limen::vector::dot( x, eye );
		m[1] = y.x; m[5] = y.y; m[9] = y.z; m[13] = -limen::vector::dot( y, eye );
		m[2] = z.x; m[6] = z.y; m[10] = z.z; m[14] = -limen::vector::dot( z, eye );
		return m;
	}
	limen::Mesh box( const pod::Vector3f& lo, const pod::Vector3f& hi, uint32_t instance ) {
		limen::stl::vector<pod::Vertex_3F> corners;
		for ( int c = 0; c < 8; ++c ) corners.push_back( { pod::Vector3f{ c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z } } );
		const limen::stl::vector<uint32_t> faces = { 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6 }; // (each face outward)
		limen::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<pod::Vertex_3F, uint32_t>();
		// (a floor: its top face only)
		const bool flat = lo.y == hi.y;
		mesh.insertVertices<pod::Vertex_3F>( corners );
		mesh.insertIndices<uint32_t>( flat ? limen::stl::vector<uint32_t>{ 2, 6, 7, 2, 7, 3 } : faces ); // (a floor faces up)
		pod::DrawCommand command = {};
		command.indices = flat ? 6 : (uint32_t) faces.size();
		command.instances = 1;
		command.instanceID = instance;
		command.vertices = 8;
		mesh.insertIndirect( command );
		mesh.updateDescriptor();
		return mesh;
	}
	// boxes (each its own instance, object and material; one flat in y is its top face only) drawn `frames` times with the shadows given (the last returned);
	// its lights a sun straight down, or as `lightsAt` makes them before each frame (its second entry empty: none past it)
	struct Box { pod::Vector3f lo, hi; pod::Vector4f color = { 1, 1, 1, 1 }; bool blended = false, additive = false; };
	using LightsAt = std::function<void( int frame, pod::Light lights[2] )>;
	// (what changes the boxes' materials and objects before each frame: they are sent again after it)
	using ChangesAt = std::function<void( int frame, limen::stl::vector<pod::Material>&, limen::stl::vector<pod::Instance::Object>& )>;
	limen::raster::Buffer<uint32_t> drawnScene( const char* shadows, const limen::stl::vector<Box>& boxes, const pod::Vector3f& eye, const pod::Vector3f& at, int frames = 1, const limen::renderer::ViewSettings* settings = NULL, const LightsAt& lightsAt = {}, const limen::renderer::ViewSeen* seen = NULL, const ChangesAt& changesAt = {} ) {
		ext::pvr::vram::initialize();
		auto& s = ext::pvr::state();
		const auto scene = ext::pvr::createScene();
		const size_t n = boxes.size();
		limen::stl::vector<limen::Mesh> meshes;
		meshes.reserve( n ); // (registered by address)
		limen::stl::vector<pod::Instance> instances( n );
		limen::stl::vector<pod::Instance::Object> objects( n );
		limen::stl::vector<pod::Material> materials( n );
		for ( size_t i = 0; i < n; ++i ) {
			const auto& b = boxes[i];
			meshes.emplace_back( box( b.lo, b.hi, (uint32_t) i ) );
			instances[i].objectID = (int32_t) i; instances[i].materialID = (int32_t) i;
			instances[i].bounds.min = b.lo; instances[i].bounds.max = b.hi; instances[i].bounds.center = ( b.lo + b.hi ) * 0.5f; instances[i].bounds.extent = ( b.hi - b.lo ) * 0.5f;
			objects[i].model = limen::matrix::identity(); objects[i].previous = objects[i].model; objects[i].color = { 1, 1, 1, 1 };
			materials[i].colorBase = b.color;
			if ( b.blended ) materials[i].modeAlpha = pod::Material::AlphaMode::BLEND;
			if ( b.additive ) materials[i].modeAlpha = pod::Material::AlphaMode::ADDITIVE;
		}
		pod::Light lights[2] = {};
		lights[0].type = limen::LightBehavior::DIRECTIONAL; lights[0].direction = { 0, -1, 0 }; lights[0].color = { 1, 1, 1 }; lights[0].intensity = 1; lights[0].indexMap = pod::Light::CASTS;
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::INSTANCES, instances.data(), n * sizeof( pod::Instance ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::OBJECTS, objects.data(), n * sizeof( pod::Instance::Object ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::MATERIALS, materials.data(), n * sizeof( pod::Material ), {} );
		ext::pvr::uploadArray( scene, limen::renderer::SceneArray::LIGHTS, lights, sizeof( lights ), {} );
		limen::renderer::DrawState state;
		state.cull = limen::renderer::Cull::NONE;
		for ( const auto& mesh : meshes ) {
			const auto drawable = ext::pvr::addDrawable( scene, ext::pvr::registerMesh( mesh ), state );
			// laid out by the box's own command (its instance)
			ext::pvr::updateDraws( drawable, (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data(), mesh.indirect.count );
		}
		limen::renderer::ViewDesc desc;
		desc.pvr = { "directional", shadows };
		const auto viewId = ext::pvr::createView( desc );
		limen::renderer::Camera camera;
		camera.eyes[0].view = lookAt( eye, at );
		camera.eyes[0].projection = limen::matrix::perspective( 1.5707963f, 1.0f, 0.1f, 0.0f );
		camera.sky[0] = camera.eyes[0].view;
		camera.position = eye;
		ext::pvr::setCamera( viewId, camera );
		ext::pvr::setScene( viewId, scene );
		if ( settings ) ext::pvr::setSettings( viewId, *settings );
		if ( seen ) ext::pvr::setSeen( viewId, *seen );
		ext::pvr::Frame frame;
		for ( int f = 0; f < frames; ++f ) {
			if ( lightsAt ) {
				for ( auto& l : lights ) l = {};
				lightsAt( f, lights );
				ext::pvr::uploadArray( scene, limen::renderer::SceneArray::LIGHTS, lights, sizeof( lights ), {} );
			}
			if ( changesAt ) {
				changesAt( f, materials, objects );
				ext::pvr::uploadArray( scene, limen::renderer::SceneArray::OBJECTS, objects.data(), n * sizeof( pod::Instance::Object ), {} );
				ext::pvr::uploadArray( scene, limen::renderer::SceneArray::MATERIALS, materials.data(), n * sizeof( pod::Material ), {} );
			}
			ext::pvr::begin( s, frame );
			frame.width = frame.height = 96;
			ext::pvr::encode( s, *s.views.get( viewId ), frame );
		}
		limen::raster::Buffer<uint32_t> image;
		ext::pvr::drawReference( s, frame, image );
		ext::pvr::releaseAll();
		ext::pvr::vram::destroy();
		return image;
	}
	// of the pixels of a red box in `a`, how many, and how many are clearly darker in `b`
	struct Reds { size_t count = 0, darker = 0; };
	Reds redsOf( const limen::raster::Buffer<uint32_t>& a, const limen::raster::Buffer<uint32_t>& b ) {
		Reds r;
		for ( size_t i = 0; i < a.data.size() && i < b.data.size(); ++i ) {
			const uint32_t x = a.data[i], y = b.data[i];
			if ( !( ( ( x >> 16 ) & 255 ) > 100 && ( ( x >> 8 ) & 255 ) < 40 ) ) continue;
			++r.count;
			if ( ( ( y >> 16 ) & 255 ) + 30 < ( ( x >> 16 ) & 255 ) ) ++r.darker;
		}
		return r;
	}
	// the floor and the box 1 m above it, seen from above and to the side
	limen::raster::Buffer<uint32_t> shadowed( const char* shadows, bool blended = false ) {
		return drawnScene( shadows, { { { -6, 0, -6 }, { 6, 0, 6 } }, { { -0.5f, 1, -0.5f }, { 0.5f, 1.5f, 0.5f }, { 1, 0, 0, 1 }, blended } }, { 0, 3, -3 }, { 0, 0.5f, 0 } );
	}
	// what a mode's receiver pass did: pixels darker than with no shadows (and none lighter), and what they were
	struct Darkened { size_t count = 0, lighter = 0, red = 0; };
	Darkened against( const limen::raster::Buffer<uint32_t>& off, const limen::raster::Buffer<uint32_t>& on ) {
		Darkened d;
		for ( size_t i = 0; i < off.data.size() && i < on.data.size(); ++i ) {
			if ( off.data[i] == on.data[i] ) continue;
			int darker = 0, lighter = 0;
			for ( int shift = 0; shift < 24; shift += 8 ) {
				const int a = ( off.data[i] >> shift ) & 255, b = ( on.data[i] >> shift ) & 255;
				if ( b < a ) ++darker; else if ( b > a ) ++lighter;
			}
			if ( lighter ) ++d.lighter;
			if ( darker ) {
				++d.count;
				const uint32_t c = off.data[i];
				if ( ( ( c >> 16 ) & 255 ) > 200 && ( ( c >> 8 ) & 255 ) < 60 ) ++d.red; // (the caster's own red)
			}
		}
		return d;
	}
}

// what the world's own visibility (setSeen: a BSP's PVS) says the eye cannot see is not drawn: a box meeting regions, none of them seen; one in a region seen,
// or meeting none, or with no regions given or the eye not among them, is
TEST(PVRBackend_WhatTheWorldsVisibilitySaysTheEyeCannotSeeIsNotDrawn, {
	// a floor across both regions, a red box in the left one, a green one in the right, both before the eye
	const limen::stl::vector<Box> boxes = { { { -6, 0, -6 }, { 6, 0, 6 } }, { { -2, 0.5f, -0.5f }, { -1, 1.5f, 0.5f }, { 1, 0, 0, 1 } }, { { 1, 0.5f, -0.5f }, { 2, 1.5f, 0.5f }, { 0, 1, 0, 1 } } };
	const limen::stl::vector<pod::Vector3f> lo = { { -6, -1, -6 }, { 0.5f, -1, -6 } }, hi = { { 0, 3, 6 }, { 6, 3, 6 } };
	const auto shown = [&]( const limen::renderer::ViewSeen* seen, size_t& reds, size_t& greens ) {
		const auto image = drawnScene( "off", boxes, { 0, 3, -4 }, { 0, 0.5f, 0 }, 1, NULL, {}, seen );
		reds = greens = 0;
		for ( uint32_t p : image.data ) {
			const uint32_t r = ( p >> 16 ) & 255, g = ( p >> 8 ) & 255, b = p & 255;
			reds += r > 80 && g < 30 && b < 30; greens += g > 80 && r < 30 && b < 30;
		}
	};
	const auto seeing = [&]( uint32_t bits, uint32_t eyes ) {
		limen::renderer::ViewSeen seen;
		seen.version = 7; seen.lo = &lo; seen.hi = &hi; seen.words = 1; seen.eyes = eyes; seen.bits.assign( eyes, bits );
		return seen;
	};
	size_t reds = 0, greens = 0;
	shown( NULL, reds, greens );
	EXPECT_GT( reds, (size_t) 20 ); EXPECT_GT( greens, (size_t) 20 );
	const size_t allReds = reds, allGreens = greens;
	auto left = seeing( 1u, 1 ), right = seeing( 2u, 1 ), both = seeing( 3u, 1 ), none = seeing( 0u, 1 ), unsaid = seeing( 1u, 0 );
	shown( &left, reds, greens ); EXPECT_EQ( reds, allReds ); EXPECT_EQ( greens, (size_t) 0 );
	shown( &right, reds, greens ); EXPECT_EQ( reds, (size_t) 0 ); EXPECT_EQ( greens, allGreens );
	shown( &both, reds, greens ); EXPECT_EQ( reds, allReds ); EXPECT_EQ( greens, allGreens );
	shown( &none, reds, greens ); EXPECT_EQ( reds, (size_t) 0 ); EXPECT_EQ( greens, (size_t) 0 );
	shown( &unsaid, reds, greens ); EXPECT_EQ( reds, allReds ); EXPECT_EQ( greens, allGreens );
	// a box in no region is drawn whatever its eye sees
	const limen::stl::vector<pod::Vector3f> farLo = { { 50, 50, 50 } }, farHi = { { 60, 60, 60 } };
	limen::renderer::ViewSeen elsewhere = seeing( 0u, 1 );
	elsewhere.lo = &farLo; elsewhere.hi = &farHi; elsewhere.version = 8;
	shown( &elsewhere, reds, greens ); EXPECT_EQ( reds, allReds ); EXPECT_EQ( greens, allGreens );
})

// blobs and projected shadows: what is under the caster (the floor) is drawn again darker; the caster is not, and nothing is lighter for it
TEST(PVRBackend_BlobAndProjectedShadowsDarkenTheFloorUnderTheCaster, {
	const auto off = shadowed( "off" );
	EXPECT_GT( drawn( off, 0xFF000000 ), (size_t) 2000 ); // (the floor and the box are there)
	for ( const char* mode : { "blob", "projected" } ) {
		const auto d = against( off, shadowed( mode ) );
		EXPECT_GT( d.count, (size_t) 20 );
		EXPECT_EQ( d.lighter, (size_t) 0 );
		EXPECT_EQ( d.red, (size_t) 0 );
		// (a blended caster casts none, as Vulkan's take only its solid texels)
		EXPECT_EQ( against( shadowed( "off", true ), shadowed( mode, true ) ).count, (size_t) 0 );
	}
})

// shadow maps: what does not move (a roof too big to be a caster) is in the map as well, kept from frame to frame: a box under it is not lit by the sun
TEST(PVRBackend_AMapsStaticOccluderShadowsWhatIsUnderIt, {
	const Box floor = { { -6, 0, -6 }, { 6, 0, 6 } }, caster = { { -1, 0, -1 }, { 1, 0.5f, 1 }, { 1, 0, 0, 1 } }, roof = { { -10, 3, -1.5f }, { 10, 3, 10 } };
	// (the box's red: as bright in the open as it is lit, darker under the roof)
	const auto r = redsOf( drawnScene( "maps", { floor, caster }, { 0, 2, -4 }, { 0, 0.25f, 0 }, 3 ), drawnScene( "maps", { floor, caster, roof }, { 0, 2, -4 }, { 0, 0.25f, 0 }, 3 ) );
	EXPECT_GT( r.count, (size_t) 50 );
	EXPECT_GT( r.darker, r.count / 2 );
})

// a scene's fog by distance: what is past its end is its colour (by the table), what is before its start is as it was
TEST(PVRBackend_AScenesFogByDistanceTakesFarThingsToItsColour, {
	const Box near = { { -1, 0, 2 }, { 1, 0.5f, 3 }, { 1, 0, 0, 1 } }, far = { { -20, 0, 60 }, { 20, 30, 61 }, { 1, 0, 0, 1 } };
	limen::renderer::ViewSettings settings;
	settings.fog.distance = { 5, 40, 1 };
	settings.fog.distanceColor = { 0, 0, 1 };
	const auto clear = drawnScene( "off", { near, far }, { 0, 1, -2 }, { 0, 1, 10 } );
	const auto fogged = drawnScene( "off", { near, far }, { 0, 1, -2 }, { 0, 1, 10 }, 1, &settings );
	// (the middle, low: the near box; high: the far one)
	const uint32_t nearClear = clear.at( 48, 70 ), nearFogged = fogged.at( 48, 70 ), farFogged = fogged.at( 48, 30 );
	EXPECT_EQ( nearClear, nearFogged );
	EXPECT_GT( farFogged & 255, 200u ); // (blue)
	EXPECT_LT( ( farFogged >> 16 ) & 255, 40u );
	EXPECT_LT( clear.at( 48, 30 ) & 255, 40u ); // (not blue without: its face is away from the sun, a dark red)
})

// an additive draw is added to what is behind it (a blended one of all alpha hides it), and in fog fades out rather than turning the fog's colour
TEST(PVRBackend_AnAdditiveDrawAddsToWhatIsBehindAndFadesInFog, {
	const Box floor = { { -6, 0, -6 }, { 6, 0, 6 }, { 0, 1, 0, 1 } };
	Box red = { { -0.5f, 1, -0.5f }, { 0.5f, 1.5f, 0.5f }, { 1, 0, 0, 1 } };
	const auto blended = drawnScene( "off", { floor, { red.lo, red.hi, red.color, true } }, { 0, 3, -3 }, { 0, 0.5f, 0 } );
	red.additive = true;
	const auto added = drawnScene( "off", { floor, red }, { 0, 3, -3 }, { 0, 0.5f, 0 } );
	// (where the blended box hides the floor, red over no green: the added one is red and green)
	size_t hidden = 0, summed = 0;
	for ( size_t i = 0; i < blended.data.size() && i < added.data.size(); ++i ) {
		const uint32_t over = blended.data[i], sum = added.data[i];
		if ( !( ( ( over >> 16 ) & 255 ) > 100 && ( ( over >> 8 ) & 255 ) < 40 ) ) continue;
		++hidden;
		if ( ( ( sum >> 16 ) & 255 ) > 100 && ( ( sum >> 8 ) & 255 ) > 100 ) ++summed;
	}
	EXPECT_GT( hidden, (size_t) 50 );
	EXPECT_GT( summed, hidden * 9 / 10 );
	// (past the fog's end: nothing added, not blue)
	limen::renderer::ViewSettings settings;
	settings.fog.distance = { 5, 40, 1 };
	settings.fog.distanceColor = { 0, 0, 1 };
	const Box far = { { -20, 0, 60 }, { 20, 30, 61 }, { 1, 0, 0, 1 }, false, true };
	const uint32_t faded = drawnScene( "off", { far }, { 0, 1, -2 }, { 0, 1, 10 }, 1, &settings ).at( 48, 30 );
	EXPECT_LT( faded & 255, 40u );
	EXPECT_LT( ( faded >> 16 ) & 255, 40u );
	EXPECT_GT( ( drawnScene( "off", { far }, { 0, 1, -2 }, { 0, 1, 10 } ).at( 48, 30 ) >> 16 ) & 255, 100u ); // (red without the fog)
})

// what is lit keeps its light while its lights are as they were, and is lit again when one changes (its colour, where it is, gone): a few frames end as
// one frame under the last frame's lights draws
TEST(PVRBackend_KeptLightIsLitAgainWhenItsLightsChange, {
	const limen::stl::vector<Box> boxes = { { { -6, 0, -6 }, { 6, 0, 6 } }, { { -0.5f, 1, -0.5f }, { 0.5f, 1.5f, 0.5f }, { 1, 1, 1, 1 } } };
	const pod::Vector3f eye = { 0, 3, -3 }, at = { 0, 0.5f, 0 };
	struct Lamp { pod::Vector3f at, color; };
	const auto lamps = []( const limen::stl::vector<Lamp>& frames ) {
		return [frames]( int frame, pod::Light lights[2] ) {
			const auto& lamp = frames[std::min<size_t>( frame, frames.size() - 1 )];
			if ( lamp.color == pod::Vector3f{} ) return; // (none)
			lights[0].type = -limen::LightBehavior::POINT; lights[0].position = lamp.at; lights[0].color = lamp.color; lights[0].intensity = 6; lights[0].range = 12;
		};
	};
	const Lamp white = { { 0, 3, 0 }, { 1, 1, 1 } }, red = { { 0, 3, 0 }, { 1, 0.2f, 0.1f } }, moved = { { 2, 2, -1 }, { 1, 0.2f, 0.1f } }, none = { {}, {} };
	const auto once = [&]( const Lamp& lamp ) { return drawnScene( "off", boxes, eye, at, 1, NULL, lamps( { lamp } ) ); };
	const auto same = []( const limen::raster::Buffer<uint32_t>& a, const limen::raster::Buffer<uint32_t>& b ) { return a.data == b.data; };
	EXPECT_FALSE( same( once( white ), once( red ) ) );
	EXPECT_FALSE( same( once( red ), once( moved ) ) );
	EXPECT_TRUE( same( drawnScene( "off", boxes, eye, at, 3, NULL, lamps( { white, white, white } ) ), once( white ) ) );
	EXPECT_TRUE( same( drawnScene( "off", boxes, eye, at, 3, NULL, lamps( { white, white, red } ) ), once( red ) ) );
	EXPECT_TRUE( same( drawnScene( "off", boxes, eye, at, 4, NULL, lamps( { white, white, red, moved } ) ), once( moved ) ) );
	EXPECT_TRUE( same( drawnScene( "off", boxes, eye, at, 3, NULL, lamps( { white, white, none } ) ), once( none ) ) );
})

// a draw is recorded once and drawn from what it recorded each frame (Drawable::Item), but recorded again when what decided it changes: a frame after one
// that changed is drawn as that frame drawn alone would be (blended, moved, coloured); and its colour, read as it is drawn, changes without it
TEST(PVRBackend_ARecordedDrawIsRecordedAgainWhenWhatDecidedItChanges, {
	const limen::stl::vector<Box> boxes = { { { -6, 0, -6 }, { 6, 0, 6 } }, { { -0.5f, 1, -0.5f }, { 0.5f, 1.5f, 0.5f }, { 1, 1, 1, 1 } } };
	const pod::Vector3f eye = { 0, 3, -3 }, at = { 0, 0.5f, 0 };
	const auto same = []( const limen::raster::Buffer<uint32_t>& a, const limen::raster::Buffer<uint32_t>& b ) { return a.data == b.data; };
	using Change = std::function<void( pod::Material&, pod::Instance::Object& )>;
	// the change made before frame `from` on (none before it): drawn three frames
	const auto changed = [&]( int from, const Change& change ) {
		return drawnScene( "volumes", boxes, eye, at, 3, NULL, {}, NULL, [=]( int frame, limen::stl::vector<pod::Material>& materials, limen::stl::vector<pod::Instance::Object>& objects ) {
			if ( frame >= from ) change( materials[1], objects[1] );
		} );
	};
	const Change blend = []( pod::Material& m, pod::Instance::Object& ) { m.colorBase = { 1, 0, 0, 0.5f }; m.modeAlpha = pod::Material::AlphaMode::BLEND; };
	const Change move = []( pod::Material&, pod::Instance::Object& o ) { o.model = limen::matrix::translate( limen::matrix::identity(), pod::Vector3f{ 1.0f, 0.25f, 0.5f } ); };
	const Change red = []( pod::Material& m, pod::Instance::Object& ) { m.colorBase = { 1, 0, 0, 1 }; };
	const Change hidden = []( pod::Material&, pod::Instance::Object& o ) { o.color = { 1, 1, 1, 0 }; };
	for ( const auto* change : { &blend, &move, &red, &hidden } ) {
		const auto from0 = changed( 0, *change ), from2 = changed( 2, *change ), never = changed( 99, *change );
		EXPECT_TRUE( same( from2, from0 ) );
		EXPECT_FALSE( same( from2, never ) );
	}
})

// shadow volumes: a caster is darkened in another's (a box under a higher one), not in its own
TEST(PVRBackend_ACasterIsInAnothersShadowVolumeNotItsOwn, {
	const Box floor = { { -6, 0, -6 }, { 6, 0, 6 } }, caster = { { -1, 0, -1 }, { 1, 0.5f, 1 }, { 1, 0, 0, 1 } }, above = { { -1.5f, 3, -1.5f }, { 1.5f, 3.5f, 1.5f }, { 0, 0, 1, 1 } };
	const auto alone = redsOf( drawnScene( "off", { floor, caster }, { 0, 2, -4 }, { 0, 0.25f, 0 } ), drawnScene( "volumes", { floor, caster }, { 0, 2, -4 }, { 0, 0.25f, 0 } ) );
	EXPECT_GT( alone.count, (size_t) 50 );
	EXPECT_EQ( alone.darker, (size_t) 0 );
	const auto under = redsOf( drawnScene( "off", { floor, caster, above }, { 0, 2, -4 }, { 0, 0.25f, 0 } ), drawnScene( "volumes", { floor, caster, above }, { 0, 2, -4 }, { 0, 0.25f, 0 } ) );
	EXPECT_GT( under.darker, under.count / 2 );
})

// a triangle across the near plane is drawn as what is in front of it: the same pixels as that part sent whole; one with a corner on the plane is a triangle,
// not a quad of no area
TEST(PVRBackend_ANearPlaneCutDrawsWhatIsInFront, {
	const uint32_t white[4] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
	const uint32_t one[3] = { 0, 1, 2 }, two[6] = { 0, 1, 2, 0, 2, 3 };
	// (the PC's projection: w - z is how far inside the near plane; C is behind it, its edges cut half way)
	const pod::Vector4f crossing[3] = { { -0.5f, -0.5f, 0.5f, 1 }, { 0.5f, -0.5f, 0.5f, 1 }, { 0.0f, 0.5f, 1.5f, 1 } };
	const pod::Vector4f inFront[4] = { { -0.5f, -0.5f, 0.5f, 1 }, { 0.5f, -0.5f, 0.5f, 1 }, { 0.25f, 0.0f, 0.5f, 1 }, { -0.25f, 0.0f, 0.5f, 1 } };
	ext::pvr::Frame cut = small(), whole = small();
	EXPECT_EQ( ext::pvr::sendForTests( cut.lists[0], crossing, white, 3, one, 3, false, ext::pvr::Cull::NONE, 64, 64 ), (size_t) 4 );
	ext::pvr::sendForTests( whole.lists[0], inFront, white, 4, two, 6, false, ext::pvr::Cull::NONE, 64, 64 );
	limen::raster::Buffer<uint32_t> a, b;
	ext::pvr::reference::draw( cut, NULL, a );
	ext::pvr::reference::draw( whole, NULL, b );
	int differ = 0;
	for ( size_t i = 0; i < a.data.size(); ++i ) differ += a.data[i] != b.data[i];
	EXPECT_EQ( differ, 0 );
	EXPECT_GT( drawn( a, cut.background ), (size_t) 200 );
	// (A on the plane: its edge to C is cut at A itself)
	const pod::Vector4f onThePlane[3] = { { -0.5f, -0.5f, 1.0f, 1 }, { 0.5f, -0.5f, 0.5f, 1 }, { 0.0f, 0.5f, 1.5f, 1 } };
	ext::pvr::Frame corner = small();
	EXPECT_EQ( ext::pvr::sendForTests( corner.lists[0], onThePlane, white, 3, one, 3, false, ext::pvr::Cull::NONE, 64, 64 ), (size_t) 3 );
	EXPECT_EQ( flatTriangles( corner.lists[0] ), (size_t) 0 );
})

// a box's shadow volume (a sun shining away from the eye, through the box onto a wall behind it): what of the wall is in it is drawn darker, the rest not
TEST(PVRBackend_AShadowVolumeDarkensWhatIsBehindTheCaster, {
	ext::pvr::Frame frame = small();
	frame.shadows = true; frame.shadowScale = 128;
	// (the eye at the origin looking along +z, a wall 10 away filling the screen: its 1/w 0.1)
	ext::pvr::HeaderDesc wall;
	wall.modifier = true;
	rectangle( frame, wall, 0, 0, 64, 64, 0.1f, 0xFFFFFFFF );
	pod::Light sun = {};
	sun.type = limen::LightBehavior::DIRECTIONAL; sun.direction = { 0, 0, 1 }; sun.color = { 1, 1, 1 }; sun.intensity = 1;
	const pod::Matrix4f viewProjection = limen::matrix::perspective( 1.5707963f, 1.0f, 0.1f, 0.0f );
	EXPECT_GT( ext::pvr::volumeForTests( frame, viewProjection, { -3, -3, 2 }, { 3, 3, 3 }, sun, { 0, 0, 0 } ), (size_t) 0 );
	{ // (an eye in the shadow, behind the box, or beside it in the box's plane: none sent, and one)
		ext::pvr::Frame inside, beside;
		inside.width = inside.height = beside.width = beside.height = 64;
		EXPECT_EQ( ext::pvr::volumeForTests( inside, viewProjection, { -3, -3, 2 }, { 3, 3, 3 }, sun, { 0, 0, 10 } ), (size_t) 0 );
		EXPECT_GT( ext::pvr::volumeForTests( beside, viewProjection, { -3, -3, 2 }, { 3, 3, 3 }, sun, { 0, 5, 10 } ), (size_t) 0 );
	}
	EXPECT_EQ( flatTriangles( frame.lists[(uint8_t) ext::pvr::List::OP_MODIFIER] ), (size_t) 0 );
	limen::raster::Buffer<uint32_t> image;
	ext::pvr::reference::draw( frame, NULL, image );
	EXPECT_EQ( image.at( 32, 32 ), 0xFF808080u ); // (the wall behind the box: 3 m either way of the middle is ~10 pixels)
	EXPECT_EQ( image.at( 3, 3 ), 0xFFFFFFFFu );
	EXPECT_EQ( image.at( 60, 32 ), 0xFFFFFFFFu );
})

// a shadow map: what is under a caster, along the light, is not lit by it; what is beside it, or between it and the light, is
TEST(PVRBackend_ADepthMapShadowsWhatIsUnderItsCasters, {
	pod::Light sun = {};
	sun.type = limen::LightBehavior::DIRECTIONAL; sun.direction = { 0, -1, 0 }; sun.color = { 1, 1, 1 }; sun.intensity = 1; sun.indexMap = pod::Light::CASTS;
	// (a 2 m square 2 m up, its two triangles)
	const pod::Vector3f casters[6] = { { -1, 2, -1 }, { 1, 2, -1 }, { 1, 2, 1 }, { -1, 2, -1 }, { 1, 2, 1 }, { -1, 2, 1 } };
	const pod::Vector3f at[4] = { { 0, 0, 0 }, { 0.5f, 0, -0.5f }, { 5, 0, 0 }, { 0, 3, 0 } };
	float seen[4] = { -1, -1, -1, -1 };
	EXPECT_TRUE( ext::pvr::visibilityForTests( &sun, 1, { 0, 1, 0 }, casters, 6, at, seen, 4 ) );
	EXPECT_NEAR( seen[0], 0.0f, 1.0e-4f );
	EXPECT_NEAR( seen[1], 0.0f, 1.0e-4f );
	EXPECT_NEAR( seen[2], 1.0f, 1.0e-4f );
	EXPECT_NEAR( seen[3], 1.0f, 1.0e-4f );
	// (no light, or one that casts no shadows: no map)
	pod::Light none = {};
	EXPECT_FALSE( ext::pvr::visibilityForTests( &none, 1, { 0, 1, 0 }, casters, 6, at, seen, 4 ) );
	sun.indexMap = -1;
	EXPECT_FALSE( ext::pvr::visibilityForTests( &sun, 1, { 0, 1, 0 }, casters, 6, at, seen, 4 ) );
})
#endif

#endif

#if LIMEN_ENV_DREAMCAST
#include <dc/pvr.h>
namespace {
	// the same fields as KallistiOS's context (its constants: depth write and texture alpha are bits that disable)
	pvr_poly_cxt_t cxtOf( const ext::pvr::HeaderDesc& d ) {
		pvr_poly_cxt_t c;
		memset( &c, 0, sizeof( c ) );
		c.list_type = (pvr_list_t) d.list;
		c.gen.alpha = d.alpha; c.gen.shading = d.gouraud; c.gen.fog_type = (pvr_fog_type_t) d.fog; c.gen.culling = (pvr_cull_mode_t) d.cull;
		c.gen.color_clamp = d.colorClamp; c.gen.clip_mode = (pvr_clip_mode_t) d.clip; c.gen.specular = d.offset; c.gen.strip_len = (pvr_strip_len_t) d.stripLength;
		c.fmt.color = PVR_CLRFMT_ARGBPACKED; c.fmt.uv = false; c.fmt.modifier = d.modifier;
		c.blend.src = (pvr_blend_mode_t) d.source; c.blend.dst = (pvr_blend_mode_t) d.destination;
		c.blend.src_enable = d.sourceAccumulator; c.blend.dst_enable = d.destinationAccumulator;
		c.depth.comparison = (pvr_depthcmp_mode_t) d.depth; c.depth.write = d.depthWrite ? PVR_DEPTHWRITE_ENABLE : PVR_DEPTHWRITE_DISABLE;
		const auto& t = d.texture;
		c.txr.enable = t.enabled;
		if ( t.enabled ) {
			c.txr.filter = (pvr_filter_mode_t) t.filter; c.txr.mipmap = t.layout.mipmap; c.txr.mipmap_bias = (pvr_mip_bias_t) t.mipBias;
			c.txr.uv_flip = (pvr_uv_flip_t) ( ( t.flipU ? 2 : 0 ) | ( t.flipV ? 1 : 0 ) ); c.txr.uv_clamp = (pvr_uv_clamp_t) ( ( t.clampU ? 2 : 0 ) | ( t.clampV ? 1 : 0 ) );
			c.txr.alpha = t.ignoreAlpha ? PVR_TXRALPHA_DISABLE : PVR_TXRALPHA_ENABLE; c.txr.env = (pvr_txr_shading_mode_t) t.shading;
			c.txr.width = t.layout.width; c.txr.height = t.layout.height;
			c.txr.format = ( (int) t.layout.pixel << 27 ) | ( t.layout.vq ? 1 << 30 : 0 ) | ( t.layout.twiddled ? 0 : 1 << 26 ) | ( t.layout.stride ? 1 << 25 : 0 );
			c.txr.base = (pvr_ptr_t) ( PVR_RAM_INT_BASE + t.layout.address );
		}
		return c;
	}
}
// the words compile makes are KallistiOS's for the same fields
TEST(PVR_HeaderWordsAreKallistiOSs, {
	limen::stl::vector<ext::pvr::HeaderDesc> descs( 3 );
	descs[0].cull = ext::pvr::Cull::CCW;
	{
		auto& d = descs[1];
		d.list = ext::pvr::List::TR; d.alpha = true; d.fog = ext::pvr::Fog::TABLE; d.depthWrite = false;
		d.source = ext::pvr::Blend::SOURCE_ALPHA; d.destination = ext::pvr::Blend::INVERSE_SOURCE_ALPHA;
		d.texture.enabled = true; d.texture.layout = { 0x10000, 64, 64, ext::pvr::Pixel::RGB565, true, true, true };
		d.texture.clampU = true; d.texture.flipV = true; d.texture.mipBias = 6; d.texture.shading = ext::pvr::Shading::MODULATE_ALPHA;
	}
	{
		auto& d = descs[2];
		d.list = ext::pvr::List::PT; d.depth = ext::pvr::Depth::LEQUAL; d.cull = ext::pvr::Cull::CW; d.offset = true; d.fog = ext::pvr::Fog::VERTEX; d.colorClamp = true; d.clip = 2; d.stripLength = 3;
		d.gouraud = false; d.sourceAccumulator = true; d.destinationAccumulator = true; d.destination = ext::pvr::Blend::OTHER_COLOR;
		d.texture.enabled = true; d.texture.layout = { 0x123460, 256, 32, ext::pvr::Pixel::ARGB4444, false, false, false, true };
		d.texture.ignoreAlpha = true; d.texture.filter = ext::pvr::Filter::NEAREST; d.texture.shading = ext::pvr::Shading::DECAL;
	}
	for ( const auto& d : descs ) {
		const auto ours = ext::pvr::compile( d );
		pvr_poly_cxt_t cxt = cxtOf( d );
		pvr_poly_hdr_t theirs;
		pvr_poly_compile( &theirs, &cxt );
		EXPECT_EQ( ours.cmd, (uint32_t) theirs.cmd );
		EXPECT_EQ( ours.mode1, (uint32_t) theirs.mode1 );
		EXPECT_EQ( ours.mode2, (uint32_t) theirs.mode2 );
		EXPECT_EQ( ours.mode3, (uint32_t) theirs.mode3 );
	}
})
// a modifier volume's header is KallistiOS's pvr_mod_compile's for the same list, instruction and culling
TEST(PVR_VolumeHeaderWordsAreKallistiOSs, {
	const ext::pvr::Volume instructions[3] = { ext::pvr::Volume::OTHER, ext::pvr::Volume::INCLUDE_LAST, ext::pvr::Volume::EXCLUDE_LAST };
	const ext::pvr::Cull culls[2] = { ext::pvr::Cull::NONE, ext::pvr::Cull::CCW };
	for ( auto instruction : instructions ) for ( auto cull : culls ) {
		const auto ours = ext::pvr::compileVolume( ext::pvr::List::OP_MODIFIER, instruction, cull );
		pvr_mod_hdr_t theirs;
		pvr_mod_compile( &theirs, PVR_LIST_OP_MOD, (uint32_t) instruction, (uint32_t) cull );
		EXPECT_EQ( ours.cmd, (uint32_t) theirs.cmd );
		EXPECT_EQ( ours.mode1, (uint32_t) theirs.mode1 );
	}
})
// the fog's density register is KallistiOS's for the same depth (pvr_fog_far_depth's, read back)
TEST(PVR_FogDensityIsKallistiOSs, {
	const uint32_t before = PVR_GET( PVR_FOG_DENSITY );
	for ( float depth : { 1.0f, 3.81f, 100.0f, 259.999f, 0.375f, 12345.0f } ) {
		pvr_fog_far_depth( depth );
		EXPECT_EQ( PVR_GET( PVR_FOG_DENSITY ) & 0xFFFF, (uint32_t) ext::pvr::FogTable::densityOf( depth ) );
	}
	PVR_SET( PVR_FOG_DENSITY, before );
})
#endif

#endif
