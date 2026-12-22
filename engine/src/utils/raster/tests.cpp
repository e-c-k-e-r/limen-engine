#include <limen/utils/raster/raster.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	// how many times each pixel of a w x h target is drawn by the triangles (a b c, a b c, ...)
	limen::raster::Buffer<int> coverage( uint32_t w, uint32_t h, const limen::stl::vector<limen::raster::Vertex>& vertices, limen::raster::Cull cull = limen::raster::Cull::NONE ) {
		limen::raster::Buffer<int> counts; counts.resize( w, h, 0 );
		for ( size_t i = 0; i + 2 < vertices.size(); i += 3 ) {
			limen::raster::Triangle t;
			if ( !limen::raster::setup( t, vertices[i], vertices[i + 1], vertices[i + 2], cull ) ) continue;
			limen::raster::draw( t, counts.rect(), [&]( const limen::raster::Fragment& f ) { ++counts.at( f.x, f.y ); } );
		}
		return counts;
	}
	limen::raster::Vertex at( float x, float y, float z = 0.0f, float invW = 1.0f ) { limen::raster::Vertex v; v.x = x; v.y = y; v.z = z; v.invW = invW; return v; }
}

// a fan around a point inside a polygon draws each pixel once: no pixel on a shared edge twice, none missed between two triangles
TEST(Raster_SharedEdgesDrawEachPixelOnce, {
	const float cx = 31.37f, cy = 29.81f;
	limen::stl::vector<limen::raster::Vertex> fan;
	const int N = 23;
	for ( int i = 0; i < N; ++i ) {
		const float a0 = 6.2831853f * i / N, a1 = 6.2831853f * ( i + 1 ) / N;
		fan.emplace_back( at( cx, cy ) );
		fan.emplace_back( at( cx + 27.3f * std::cos( a0 ), cy + 25.9f * std::sin( a0 ) ) );
		fan.emplace_back( at( cx + 27.3f * std::cos( a1 ), cy + 25.9f * std::sin( a1 ) ) );
	}
	auto counts = coverage( 64, 64, fan );
	int twice = 0, missed = 0;
	for ( int y = 0; y < 64; ++y ) for ( int x = 0; x < 64; ++x ) {
		const int n = counts.at( x, y );
		if ( n > 1 ) ++twice;
		// well inside the polygon (its inner circle, less a pixel): must be drawn
		const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
		if ( n == 0 && std::sqrt( dx * dx + dy * dy ) < 24.0f ) ++missed;
	}
	EXPECT_EQ( twice, 0 );
	EXPECT_EQ( missed, 0 );
})

// a square whose corners sit on pixel centres: the centres on its top and left edges are its, those on the bottom and right are the neighbours'
TEST(Raster_TopLeftFillRule, {
	auto square = []( float x0, float y0, float x1, float y1 ) {
		return limen::stl::vector<limen::raster::Vertex>{ at( x0, y0 ), at( x1, y0 ), at( x1, y1 ), at( x0, y0 ), at( x1, y1 ), at( x0, y1 ) };
	};
	auto counts = coverage( 16, 16, square( 0.5f, 0.5f, 4.5f, 4.5f ) );
	int drawn = 0;
	for ( int y = 0; y < 16; ++y ) for ( int x = 0; x < 16; ++x ) {
		if ( counts.at( x, y ) ) ++drawn;
		if ( x < 4 && y < 4 ) EXPECT_EQ( counts.at( x, y ), 1 );
	}
	EXPECT_EQ( drawn, 16 );

	// its neighbour to the right and the one below share its edges and draw none of its pixels
	auto pair = square( 0.5f, 0.5f, 4.5f, 4.5f );
	for ( auto& v : square( 4.5f, 0.5f, 8.5f, 4.5f ) ) pair.emplace_back( v );
	for ( auto& v : square( 0.5f, 4.5f, 4.5f, 8.5f ) ) pair.emplace_back( v );
	counts = coverage( 16, 16, pair );
	drawn = 0;
	for ( int y = 0; y < 16; ++y ) for ( int x = 0; x < 16; ++x ) {
		EXPECT_LE( counts.at( x, y ), 1 );
		drawn += counts.at( x, y );
	}
	EXPECT_EQ( drawn, 48 );
})

// clockwise on the screen (y down) is what Cull::CW drops; either winding draws the same pixels
TEST(Raster_CullsByWindingOnTheScreen, {
	limen::raster::Triangle t;
	const auto a = at( 1, 1 ), b = at( 9, 1 ), c = at( 1, 9 ); // right, then down-left: clockwise as seen
	EXPECT_TRUE( limen::raster::setup( t, a, b, c ) );
	EXPECT_TRUE( t.clockwise );
	EXPECT_FALSE( limen::raster::setup( t, a, b, c, limen::raster::Cull::CW ) );
	EXPECT_TRUE( limen::raster::setup( t, a, b, c, limen::raster::Cull::CCW ) );
	EXPECT_FALSE( limen::raster::setup( t, a, c, b, limen::raster::Cull::CCW ) );

	auto cw = coverage( 12, 12, { a, b, c } ), ccw = coverage( 12, 12, { a, c, b } );
	EXPECT_TRUE( cw.data == ccw.data );

	// nothing to draw: no area, or not a number
	EXPECT_FALSE( limen::raster::setup( t, a, a, c ) );
	EXPECT_FALSE( limen::raster::setup( t, a, at( 5, 5 ), at( 9, 9 ) ) );
	EXPECT_FALSE( limen::raster::setup( t, a, b, at( NAN, 3 ) ) );
})

// the weights are of the vertices as given, whichever way they wind: a vertex on a pixel centre gives that pixel its depth and its attributes
// (a top-left corner: both its edges are top or left ones, so its centre is the triangle's)
TEST(Raster_WeightsFollowTheGivenOrder, {
	for ( int flip = 0; flip < 2; ++flip ) {
		limen::stl::vector<limen::raster::Vertex> v = { at( 2.5f, 2.5f, 0.25f ), at( 20.5f, 2.5f, 0.5f ), at( 2.5f, 18.5f, 0.75f ) };
		if ( flip ) std::swap( v[1], v[2] );
		limen::raster::Triangle t;
		EXPECT_TRUE( limen::raster::setup( t, v[0], v[1], v[2] ) );
		bool seen = false;
		float maxError = 0.0f;
		limen::raster::draw( t, limen::raster::Rect{ 0, 0, 32, 32 }, [&]( const limen::raster::Fragment& f ) {
			if ( f.x == 2 && f.y == 2 ) {
				seen = true;
				EXPECT_NEAR( f.z, 0.25f, 1.0e-5f );
				EXPECT_NEAR( f.b0, 1.0f, 1.0e-5f );
			}
			// all three at 1/w 1: the weights are the screen's, and give back the pixel's own position
			const float px = limen::raster::interpolate( f, v[0].x, v[1].x, v[2].x ), py = limen::raster::interpolate( f, v[0].y, v[1].y, v[2].y );
			maxError = std::max( { maxError, std::fabs( px - ( f.x + 0.5f ) ), std::fabs( py - ( f.y + 0.5f ) ) } );
			EXPECT_NEAR( f.b0 + f.b1 + f.b2, 1.0f, 1.0e-5f );
		} );
		EXPECT_TRUE( seen );
		EXPECT_LT( maxError, 1.0e-3f );
	}
})

// attributes are interpolated in perspective: w itself, so interpolated, is the inverse of 1/w interpolated on the screen
TEST(Raster_PerspectiveCorrectWeights, {
	const float w0 = 1.0f, w1 = 4.0f, w2 = 10.0f;
	const auto a = at( 1.0f, 1.0f, 0.0f, 1.0f / w0 ), b = at( 60.0f, 4.0f, 0.0f, 1.0f / w1 ), c = at( 8.0f, 50.0f, 0.0f, 1.0f / w2 );
	limen::raster::Triangle t;
	EXPECT_TRUE( limen::raster::setup( t, a, b, c ) );
	float maxError = 0.0f, maxAffine = 0.0f;
	int drawn = 0;
	limen::raster::draw( t, limen::raster::Rect{ 0, 0, 64, 64 }, [&]( const limen::raster::Fragment& f ) {
		// the screen's weights, from the pixel's position
		const float px = f.x + 0.5f, py = f.y + 0.5f;
		const float area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
		const float l1 = ( ( px - a.x ) * ( c.y - a.y ) - ( py - a.y ) * ( c.x - a.x ) ) / area;
		const float l2 = ( ( b.x - a.x ) * ( py - a.y ) - ( b.y - a.y ) * ( px - a.x ) ) / area;
		const float l0 = 1.0f - l1 - l2;
		const float invW = l0 * a.invW + l1 * b.invW + l2 * c.invW;
		const float w = limen::raster::interpolate( f, w0, w1, w2 );
		maxError = std::max( maxError, std::fabs( w * invW - 1.0f ) );
		maxAffine = std::max( maxAffine, std::fabs( ( l0 * w0 + l1 * w1 + l2 * w2 ) * invW - 1.0f ) );
		++drawn;
	} );
	EXPECT_GT( drawn, 1000 );
	EXPECT_LT( maxError, 1.0e-3f );
	EXPECT_GT( maxAffine, 0.1f ); // (an affine interpolation would be far off)
})

// a triangle drawn tile by tile draws what it draws whole; a vertex far off the screen draws what lies on it
TEST(Raster_ClipRectsPartitionTheTarget, {
	const auto a = at( -3000.0f, -20.0f ), b = at( 70.0f, 5.0f ), c = at( 10.0f, 1.0e9f );
	limen::raster::Triangle t;
	EXPECT_TRUE( limen::raster::setup( t, a, b, c ) );
	limen::raster::Buffer<int> whole, tiled; whole.resize( 64, 48, 0 ); tiled.resize( 64, 48, 0 );
	limen::raster::draw( t, whole.rect(), [&]( const limen::raster::Fragment& f ) { ++whole.at( f.x, f.y ); } );
	for ( int32_t ty = 0; ty < 48; ty += 16 ) for ( int32_t tx = 0; tx < 64; tx += 16 )
		limen::raster::draw( t, limen::raster::Rect{ tx, ty, tx + 16, ty + 16 }, [&]( const limen::raster::Fragment& f ) {
			EXPECT_TRUE( f.x >= tx && f.x < tx + 16 && f.y >= ty && f.y < ty + 16 );
			++tiled.at( f.x, f.y );
		} );
	EXPECT_TRUE( whole.data == tiled.data );
	int drawn = 0;
	for ( auto n : whole.data ) { EXPECT_LE( n, 1 ); drawn += n; }
	EXPECT_GT( drawn, 1000 );
})
