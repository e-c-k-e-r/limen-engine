#include <limen/utils/mesh/unwrap.h>
#include <limen/utils/math/quant.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	typedef pod::Vector3f V3;
	typedef pod::Vector2f V2;

	// a quad's two triangles (a, b, c, d around it, facing out of its winding)
	void quad( limen::stl::vector<V3>& corners, const V3& a, const V3& b, const V3& c, const V3& d ) {
		for ( const V3& p : { a, b, c, a, c, d } ) corners.emplace_back( p );
	}
	// a box of `size` at `at`, facing out
	void box( limen::stl::vector<V3>& corners, const V3& at, const V3& size ) {
		const float x0 = at.x, y0 = at.y, z0 = at.z, x1 = at.x + size.x, y1 = at.y + size.y, z1 = at.z + size.z;
		quad( corners, { x0, y0, z1 }, { x1, y0, z1 }, { x1, y1, z1 }, { x0, y1, z1 } );
		quad( corners, { x1, y0, z0 }, { x0, y0, z0 }, { x0, y1, z0 }, { x1, y1, z0 } );
		quad( corners, { x1, y0, z1 }, { x1, y0, z0 }, { x1, y1, z0 }, { x1, y1, z1 } );
		quad( corners, { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z1 }, { x0, y1, z0 } );
		quad( corners, { x0, y1, z1 }, { x1, y1, z1 }, { x1, y1, z0 }, { x0, y1, z0 } );
		quad( corners, { x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 } );
	}
	// two triangles' insides meet, more than `tolerance` (of the page) into each other
	bool meet( const V2* a, const V2* b, float tolerance ) {
		const V2* both[2] = { a, b };
		for ( int t = 0; t < 2; ++t ) for ( int e = 0; e < 3; ++e ) {
			const V2& p = both[t][e];
			const V2& q = both[t][( e + 1 ) % 3];
			V2 axis = { p.y - q.y, q.x - p.x };
			const float l = std::sqrt( axis.x * axis.x + axis.y * axis.y );
			if ( l <= 0 ) continue;
			axis = { axis.x / l, axis.y / l };
			float minA = INFINITY, maxA = -INFINITY, minB = INFINITY, maxB = -INFINITY;
			for ( int i = 0; i < 3; ++i ) {
				const float da = axis.x * a[i].x + axis.y * a[i].y, db = axis.x * b[i].x + axis.y * b[i].y;
				minA = std::min( minA, da ); maxA = std::max( maxA, da );
				minB = std::min( minB, db ); maxB = std::max( maxB, db );
			}
			if ( maxA <= minB + tolerance || maxB <= minA + tolerance ) return false;
		}
		return true;
	}
	// how many pairs of triangles lie over each other on the page
	size_t overlapping( const pod::Unwrap& unwrap ) {
		size_t count = 0;
		const size_t triangles = unwrap.sts.size() / 3;
		for ( size_t a = 0; a < triangles; ++a ) for ( size_t b = a + 1; b < triangles; ++b ) if ( meet( &unwrap.sts[a * 3], &unwrap.sts[b * 3], 1.0e-5f ) ) ++count;
		return count;
	}
	bool inside( const pod::Unwrap& unwrap ) {
		for ( const auto& st : unwrap.sts ) if ( !( st.x >= 0 && st.x <= 1 && st.y >= 0 && st.y <= 1 ) ) return false;
		return true;
	}
}

// a box is six charts (one a face: no two of its faces are within the angle), each a rectangle along the page's sides, none over another
TEST(Unwrap_ABoxIsSixRectanglesAlongThePage, {
	limen::stl::vector<V3> corners;
	box( corners, { -1, 0, 2 }, { 2, 1, 0.5f } );
	pod::Unwrap::Settings settings;
	settings.resolution = 128;
	pod::Unwrap unwrap;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_EQ( unwrap.count, (uint32_t) 6 );
	EXPECT_EQ( overlapping( unwrap ), (size_t) 0 );
	EXPECT_TRUE( inside( unwrap ) );
	for ( size_t face = 0; face < 6; ++face ) {
		// (a face's six corners take two places along each side of the page)
		limen::stl::vector<float> xs, ys;
		for ( size_t i = 0; i < 6; ++i ) {
			const auto& st = unwrap.sts[face * 6 + i];
			bool x = false, y = false;
			for ( float v : xs ) x |= std::fabs( v - st.x ) < 1.0e-5f;
			for ( float v : ys ) y |= std::fabs( v - st.y ) < 1.0e-5f;
			if ( !x ) xs.emplace_back( st.x );
			if ( !y ) ys.emplace_back( st.y );
		}
		EXPECT_EQ( xs.size(), (size_t) 2 );
		EXPECT_EQ( ys.size(), (size_t) 2 );
	}
})

// a face's edge texels' centres are on its edges (just inside): 3 m by 1 m at 10 texels a metre spans 30 texels by 10 from the centre of its first
TEST(Unwrap_AFaceSpansFromItsFirstTexelsCentreToItsLasts, {
	limen::stl::vector<V3> corners;
	quad( corners, { 0, 0, 0 }, { 3, 0, 0 }, { 3, 1, 0 }, { 0, 1, 0 } );
	pod::Unwrap::Settings settings;
	settings.resolution = 64;
	settings.texelsPerUnit = 10;
	settings.padding = 1;
	pod::Unwrap unwrap;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	float x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
	for ( const auto& st : unwrap.sts ) { x0 = std::min( x0, st.x * 64 ); x1 = std::max( x1, st.x * 64 ); y0 = std::min( y0, st.y * 64 ); y1 = std::max( y1, st.y * 64 ); }
	EXPECT_NEAR( x1 - x0, 30.0f + 2.0f / 256.0f, 1.0e-3f );
	EXPECT_NEAR( y1 - y0, 10.0f + 2.0f / 256.0f, 1.0e-3f );
	EXPECT_NEAR( x0 - std::floor( x0 ), 0.5f - 1.0f / 256.0f, 1.0e-3f );
	EXPECT_NEAR( y0 - std::floor( y0 ), 0.5f - 1.0f / 256.0f, 1.0e-3f );
	EXPECT_NEAR( unwrap.covered, 30.0f * 10.0f / ( 64.0f * 64.0f ), 1.0e-2f );
})

// a sixteen-sided column (22.5 degrees a side) unrolls: one chart round it, but for where its two ends meet
TEST(Unwrap_AColumnUnrolls, {
	limen::stl::vector<V3> corners;
	const int sides = 16;
	for ( int i = 0; i < sides; ++i ) {
		const float a = 6.28318531f * i / sides, b = 6.28318531f * ( i + 1 ) / sides;
		quad( corners, { std::cos( a ), 0, std::sin( a ) }, { std::cos( a ), 2, std::sin( a ) }, { std::cos( b ), 2, std::sin( b ) }, { std::cos( b ), 0, std::sin( b ) } );
	}
	pod::Unwrap::Settings settings;
	settings.resolution = 256;
	settings.angle = 30;
	pod::Unwrap unwrap;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_GE( unwrap.count, (uint32_t) 1 );
	EXPECT_LE( unwrap.count, (uint32_t) 2 );
	// (and at the angle under its sides' turn: a chart a side)
	settings.angle = 20;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_EQ( unwrap.count, (uint32_t) 16 );
	EXPECT_EQ( overlapping( unwrap ), (size_t) 0 );
	settings.angle = 30;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_EQ( overlapping( unwrap ), (size_t) 0 );
	EXPECT_TRUE( inside( unwrap ) );
})

// a ramp that winds round twice (it curves two ways: what is unfolded of it does not close) is not laid over itself
TEST(Unwrap_ASpiralIsNotLaidOverItself, {
	limen::stl::vector<V3> corners;
	const int steps = 48;
	for ( int i = 0; i < steps; ++i ) {
		const float a = 6.28318531f * 2 * i / steps, b = 6.28318531f * 2 * ( i + 1 ) / steps;
		const float ya = 0.1f * i, yb = 0.1f * ( i + 1 );
		quad( corners, { std::cos( a ), ya, std::sin( a ) }, { 3 * std::cos( a ), ya, 3 * std::sin( a ) }, { 3 * std::cos( b ), yb, 3 * std::sin( b ) }, { std::cos( b ), yb, std::sin( b ) } );
	}
	pod::Unwrap::Settings settings;
	settings.resolution = 256;
	settings.angle = 45;
	pod::Unwrap unwrap;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_GE( unwrap.count, (uint32_t) 2 );
	EXPECT_EQ( overlapping( unwrap ), (size_t) 0 );
	EXPECT_TRUE( inside( unwrap ) );
})

// boxes of all sizes fill the page: most of it is their charts' rectangles
TEST(Unwrap_BoxesFillThePage, {
	limen::stl::vector<V3> corners;
	uint32_t seed = 12345;
	auto next = [&]{ seed = seed * 1664525u + 1013904223u; return ( seed >> 8 ) / 16777216.0f; };
	for ( int i = 0; i < 150; ++i ) box( corners, { i * 10.0f, 0, 0 }, { 0.2f + next() * 4.0f, 0.2f + next() * 3.0f, 0.2f + next() * 2.0f } );
	pod::Unwrap::Settings settings;
	settings.resolution = 512;
	pod::Unwrap unwrap;
	EXPECT_TRUE( limen::mesh::unwrap( corners, settings, unwrap ) );
	EXPECT_EQ( unwrap.count, (uint32_t) ( 150 * 6 ) );
	EXPECT_GT( unwrap.filled, 0.85f );
	EXPECT_LE( unwrap.filled, 1.0f );
	EXPECT_TRUE( inside( unwrap ) );
})

// a baked page's undrawn texels take the light beside them, a pass a texel further; a texel drawn black (alpha one) is real dark, not filled
TEST(Lightmap_DilateFillsWhatNoFaceDrewAndKeepsTheDark, {
	pod::Image image;
	image.size = { 8, 8 };
	image.pixels.assign( 8 * 8 * 4, 0 );
	auto at = [&]( int x, int y ) { return &image.pixels[( y * 8 + x ) * 4]; };
	limen::quant::encodeRGBE( { 1.0f, 0.5f, 0.25f }, at( 2, 2 ) );
	at( 5, 5 )[3] = 1;
	limen::lightmap::dilate( image, 1 );
	const auto lit = limen::quant::decodeRGBE( at( 3, 3 ) );
	EXPECT_NEAR( lit.x, 1.0f, 0.01f );
	EXPECT_NEAR( lit.y, 0.5f, 0.01f );
	EXPECT_NEAR( lit.z, 0.25f, 0.01f );
	EXPECT_EQ( (int) at( 5, 5 )[3], 1 );
	EXPECT_NEAR( limen::quant::decodeRGBE( at( 6, 6 ) ).x, 0.0f, 1.0e-6f );
	EXPECT_GT( (int) at( 6, 6 )[3], 0 );
	EXPECT_EQ( (int) at( 0, 7 )[3], 0 ); // (two texels from anything: a second pass's)
	limen::lightmap::dilate( image, 1 );
	EXPECT_GT( (int) at( 0, 0 )[3], 0 );
})
