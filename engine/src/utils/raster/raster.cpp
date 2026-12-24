#include <limen/utils/raster/raster.h>
#include <limen/utils/math/math.h>
#include <cmath>

namespace {
	// a vertex this far off the screen is held there: the edges' products stay inside 64 bits
	constexpr float LIMIT = (float) ( 1 << 20 );

	int64_t fixed( float f ) {
		return (int64_t) std::llround( std::clamp( f, -LIMIT, LIMIT ) * (float) ( 1 << limen::raster::SUBPIXEL ) );
	}
	int64_t floorDiv( int64_t a, int64_t b ) {
		int64_t q = a / b;
		return ( a % b != 0 && ( ( a < 0 ) != ( b < 0 ) ) ) ? q - 1 : q;
	}
}

bool limen::raster::setup( Triangle& t, const Vertex& a, const Vertex& b, const Vertex& c, Cull cull ) {
	const Vertex* v[3] = { &a, &b, &c };
	int64_t x[3], y[3];
	for ( int i = 0; i < 3; ++i ) {
		if ( !limen::math::isFinite( v[i]->x ) || !limen::math::isFinite( v[i]->y ) ) return false;
		x[i] = ::fixed( v[i]->x );
		y[i] = ::fixed( v[i]->y );
	}

	// twice the area, > 0 when it winds clockwise on the screen (y down)
	int64_t area = ( x[1] - x[0] ) * ( y[2] - y[0] ) - ( y[1] - y[0] ) * ( x[2] - x[0] );
	if ( area == 0 ) return false;
	t.clockwise = area > 0;
	if ( cull == Cull::CW && t.clockwise ) return false;
	if ( cull == Cull::CCW && !t.clockwise ) return false;

	uint8_t order[3] = { 0, 1, 2 };
	if ( !t.clockwise ) { std::swap( order[1], order[2] ); area = -area; }
	for ( int k = 0; k < 3; ++k ) {
		t.order[k] = order[k];
		t.x[k] = x[order[k]];
		t.y[k] = y[order[k]];
		t.z[k] = v[k]->z;
		t.invW[k] = v[k]->invW;
	}
	t.area = area;

	// clockwise with y down: a top edge runs right along the top, a left edge runs up
	for ( int i = 0; i < 3; ++i ) {
		const int j = ( i + 1 ) % 3;
		const int64_t dx = t.x[j] - t.x[i], dy = t.y[j] - t.y[i];
		t.topLeft[i] = dy < 0 || ( dy == 0 && dx > 0 );
	}

	// the pixels whose centres (+0.5) lie within its extent
	const int64_t one = int64_t(1) << SUBPIXEL, half = one >> 1;
	const int64_t minX = std::min( { t.x[0], t.x[1], t.x[2] } ), maxX = std::max( { t.x[0], t.x[1], t.x[2] } );
	const int64_t minY = std::min( { t.y[0], t.y[1], t.y[2] } ), maxY = std::max( { t.y[0], t.y[1], t.y[2] } );
	t.bounds.x0 = (int32_t) -::floorDiv( -( minX - half ), one ); // ceil
	t.bounds.y0 = (int32_t) -::floorDiv( -( minY - half ), one );
	t.bounds.x1 = (int32_t) ::floorDiv( maxX - half, one ) + 1;
	t.bounds.y1 = (int32_t) ::floorDiv( maxY - half, one ) + 1;
	return true;
}
