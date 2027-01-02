#include <limen/engine/gi/brick.h>

#if !LIMEN_ENV_DREAMCAST
#include <cmath>
#include <algorithm>

namespace {
	// Ericson, Real-Time Collision Detection, 5.1.5
	pod::Vector3f closest( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c ) {
		const pod::Vector3f ab = b - a, ac = c - a, ap = p - a;
		const float d1 = limen::vector::dot( ab, ap ), d2 = limen::vector::dot( ac, ap );
		if ( d1 <= 0 && d2 <= 0 ) return a;
		const pod::Vector3f bp = p - b;
		const float d3 = limen::vector::dot( ab, bp ), d4 = limen::vector::dot( ac, bp );
		if ( d3 >= 0 && d4 <= d3 ) return b;
		const float vc = d1 * d4 - d3 * d2;
		if ( vc <= 0 && d1 >= 0 && d3 <= 0 ) return a + ab * ( d1 / ( d1 - d3 ) );
		const pod::Vector3f cp = p - c;
		const float d5 = limen::vector::dot( ab, cp ), d6 = limen::vector::dot( ac, cp );
		if ( d6 >= 0 && d5 <= d6 ) return c;
		const float vb = d5 * d2 - d1 * d6;
		if ( vb <= 0 && d2 >= 0 && d6 <= 0 ) return a + ac * ( d2 / ( d2 - d6 ) );
		const float va = d3 * d6 - d5 * d4;
		if ( va <= 0 && ( d4 - d3 ) >= 0 && ( d5 - d6 ) >= 0 ) return b + ( c - b ) * ( ( d4 - d3 ) / ( ( d4 - d3 ) + ( d5 - d6 ) ) );
		const float denom = 1.0f / ( va + vb + vc );
		return a + ab * ( vb * denom ) + ac * ( vc * denom );
	}

	constexpr float SCALE = 32766.0f;

	uint64_t key( const pod::Vector3i& cell ) {
		constexpr int32_t BIAS = 1 << 20;
		return ( uint64_t( cell.x + BIAS ) & 0x1FFFFF ) | ( ( uint64_t( cell.y + BIAS ) & 0x1FFFFF ) << 21 ) | ( ( uint64_t( cell.z + BIAS ) & 0x1FFFFF ) << 42 );
	}
}

pod::Vector3f limen::gi::closestPoint( const pod::Vector3f& point, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c ) {
	return closest( point, a, b, c );
}

uint16_t limen::gi::packNormal( const pod::Vector3f& normal ) {
	// octahedral: sphere folded onto the square (Cigolle et al.)
	const float l1 = std::abs( normal.x ) + std::abs( normal.y ) + std::abs( normal.z );
	float x = l1 > 0 ? normal.x / l1 : 0, y = l1 > 0 ? normal.y / l1 : 1, z = l1 > 0 ? normal.z / l1 : 0;
	if ( z < 0 ) {
		const float ox = x, oy = y;
		x = ( 1.0f - std::abs( oy ) ) * ( ox >= 0 ? 1.0f : -1.0f );
		y = ( 1.0f - std::abs( ox ) ) * ( oy >= 0 ? 1.0f : -1.0f );
	}
	const auto byte = []( float v ) { return uint16_t( std::lround( std::clamp( v * 0.5f + 0.5f, 0.0f, 1.0f ) * 255.0f ) ); };
	return byte( x ) | ( byte( y ) << 8 );
}

pod::Vector3f limen::gi::unpackNormal( uint16_t packed ) {
	const float x = float( packed & 0xFF ) / 255.0f * 2.0f - 1.0f, y = float( packed >> 8 ) / 255.0f * 2.0f - 1.0f;
	float nx = x, ny = y, nz = 1.0f - std::abs( x ) - std::abs( y );
	if ( nz < 0 ) {
		nx = ( 1.0f - std::abs( y ) ) * ( x >= 0 ? 1.0f : -1.0f );
		ny = ( 1.0f - std::abs( x ) ) * ( y >= 0 ? 1.0f : -1.0f );
	}
	const float l = std::sqrt( nx * nx + ny * ny + nz * nz );
	return l > 0 ? pod::Vector3f{ nx / l, ny / l, nz / l } : pod::Vector3f{ 0, 1, 0 };
}

limen::gi::BrickGrid::BrickGrid( float voxelSize, uint32_t band ) : m_voxelSize( voxelSize ), m_band( band ) {}

void limen::gi::BrickGrid::clear() {
	this->m_bricks.clear();
	this->m_index.clear();
	this->m_known = 0;
}

const limen::gi::Brick* limen::gi::BrickGrid::find( const pod::Vector3i& cell ) const {
	auto it = this->m_index.find( key( cell ) );
	return it == this->m_index.end() ? NULL : &this->m_bricks[it->second];
}

pod::Vector3i limen::gi::BrickGrid::cellOf( const pod::Vector3f& point ) const {
	const float inv = 1.0f / this->brickSize();
	return { int32_t( std::floor( point.x * inv ) ), int32_t( std::floor( point.y * inv ) ), int32_t( std::floor( point.z * inv ) ) };
}

limen::gi::Brick& limen::gi::BrickGrid::obtain( const pod::Vector3i& cell ) {
	auto it = this->m_index.find( key( cell ) );
	if ( it != this->m_index.end() ) return this->m_bricks[it->second];
	this->m_index[key( cell )] = uint32_t( this->m_bricks.size() );
	auto& brick = this->m_bricks.emplace_back();
	brick.cell = cell;
	if ( this->owner ) {
		const float size = this->brickSize();
		brick.owner = this->owner( { ( cell.x + 0.5f ) * size, ( cell.y + 0.5f ) * size, ( cell.z + 0.5f ) * size } );
	}
	return brick;
}

const limen::gi::Voxel* limen::gi::BrickGrid::voxelAt( const pod::Vector3f& point ) const {
	const auto cell = this->cellOf( point );
	const Brick* brick = this->find( cell );
	if ( !brick ) return NULL;
	const float size = this->m_voxelSize;
	auto at = [&]( float p, int32_t c ) { return std::clamp( int32_t( std::floor( p / size ) ) - c * int32_t( BRICK_SIZE ), 0, int32_t( BRICK_SIZE ) - 1 ); };
	const auto& voxel = brick->voxels[at( point.x, cell.x ) + BRICK_SIZE * ( at( point.y, cell.y ) + BRICK_SIZE * at( point.z, cell.z ) )];
	return voxel.distance == VOXEL_UNKNOWN ? NULL : &voxel;
}

bool limen::gi::BrickGrid::distance( const pod::Vector3f& point, float& distance ) const {
	const Voxel* voxel = this->voxelAt( point );
	if ( !voxel ) return false;
	distance = float( voxel->distance ) / SCALE * this->bandSize();
	return true;
}

bool limen::gi::BrickGrid::replaces( int16_t q, int16_t existing ) {
	if ( existing == VOXEL_UNKNOWN ) return true;
	return std::abs( q ) < std::abs( existing ) || ( std::abs( q ) == std::abs( existing ) && q > existing );
}

void limen::gi::BrickGrid::merge( const BrickGrid& other ) {
	if ( other.m_voxelSize != this->m_voxelSize || other.m_band != this->m_band ) return;
	for ( const auto& source : other.m_bricks ) {
		Brick* brick = NULL;
		for ( uint32_t v = 0; v < BRICK_VOXELS; ++v ) {
			const Voxel& from = source.voxels[v];
			if ( from.distance == VOXEL_UNKNOWN ) continue;
			if ( !brick ) {
				const size_t before = this->m_bricks.size();
				brick = &this->obtain( source.cell );
				if ( this->m_bricks.size() != before ) brick->owner = source.owner;
			}
			auto& voxel = brick->voxels[v];
			if ( !replaces( from.distance, voxel.distance ) ) continue;
			if ( voxel.distance == VOXEL_UNKNOWN ) ++this->m_known;
			voxel = from;
		}
	}
}

void limen::gi::BrickGrid::add( const Triangle& triangle ) {
	const pod::Vector3f& a = triangle.points[0], &b = triangle.points[1], &c = triangle.points[2], &n = triangle.normal;
	const float vs = this->m_voxelSize, bs = this->brickSize(), band = this->bandSize();
	const float band2 = band * band;
	const uint16_t packed = packNormal( triangle.normal );
	const pod::Vector3f e0 = b - a, e1 = c - a;
	const float d00 = limen::vector::dot( e0, e0 ), d01 = limen::vector::dot( e0, e1 ), d11 = limen::vector::dot( e1, e1 );
	const float denominator = d00 * d11 - d01 * d01;
	const bool hasLightmap = triangle.lightmap >= 0 && std::abs( denominator ) > 1.0e-12f;
	const float radius = std::sqrt( 3.0f ) * bs * 0.5f; // of the sphere about a brick
	// a voxel is at least that far from the plane and the box, skip the triangle past the band; a sliver has no plane
	const pod::Vector3f cut = limen::vector::cross( e0, e1 );
	const float cutLength = std::sqrt( limen::vector::dot( cut, cut ) );
	const bool plane = cutLength > 1.0e-10f;
	const pod::Vector3f up = plane ? cut / cutLength : pod::Vector3f{ 0, 1, 0 };
	const pod::Vector3f boxLo = limen::vector::min( limen::vector::min( a, b ), c ), boxHi = limen::vector::max( limen::vector::max( a, b ), c );
	const pod::Vector3f none = { 0, 0, 0 };

	const pod::Vector3f margin = { band, band, band };
	const pod::Vector3i cellLo = this->cellOf( boxLo - margin ), cellHi = this->cellOf( boxHi + margin );

	for ( int32_t cz = cellLo.z; cz <= cellHi.z; ++cz )
	for ( int32_t cy = cellLo.y; cy <= cellHi.y; ++cy )
	for ( int32_t cx = cellLo.x; cx <= cellHi.x; ++cx ) {
		const pod::Vector3f centre = { ( cx + 0.5f ) * bs, ( cy + 0.5f ) * bs, ( cz + 0.5f ) * bs };
		if ( plane && std::abs( limen::vector::dot( up, centre - a ) ) > band + radius ) continue;
		const pod::Vector3f gap = centre - closest( centre, a, b, c );
		if ( limen::vector::dot( gap, gap ) > ( band + radius ) * ( band + radius ) ) continue;

		auto reach = [&]( float lo, float hi, int32_t cell, int32_t& first, int32_t& last ) {
			first = std::max( 0, int32_t( std::floor( ( lo - band ) / vs - 0.5f ) ) - cell * int32_t( BRICK_SIZE ) );
			last = std::min( int32_t( BRICK_SIZE ) - 1, int32_t( std::ceil( ( hi + band ) / vs - 0.5f ) ) - cell * int32_t( BRICK_SIZE ) );
		};
		int32_t x0, x1, y0, y1, z0, z1;
		reach( boxLo.x, boxHi.x, cx, x0, x1 ); reach( boxLo.y, boxHi.y, cy, y0, y1 ); reach( boxLo.z, boxHi.z, cz, z0, z1 );

		Brick* brick = const_cast<Brick*>( this->find( { cx, cy, cz } ) );
		for ( int32_t z = z0; z <= z1; ++z )
		for ( int32_t y = y0; y <= y1; ++y )
		for ( int32_t x = x0; x <= x1; ++x ) {
			const pod::Vector3f p = { ( cx * int32_t( BRICK_SIZE ) + x + 0.5f ) * vs, ( cy * int32_t( BRICK_SIZE ) + y + 0.5f ) * vs, ( cz * int32_t( BRICK_SIZE ) + z + 0.5f ) * vs };
			const float height = plane ? limen::vector::dot( up, p - a ) : 0.0f;
			const pod::Vector3f outside = limen::vector::max( limen::vector::max( boxLo - p, p - boxHi ), none );
			const float least2 = std::max( height * height, limen::vector::dot( outside, outside ) );
			if ( least2 > band2 ) continue;
			if ( brick ) {
				const int16_t had = brick->voxels[x + BRICK_SIZE * ( y + BRICK_SIZE * z )].distance;
				if ( had != VOXEL_UNKNOWN && std::sqrt( least2 ) / band * SCALE - 0.5f > float( std::abs( int32_t( had ) ) ) ) continue;
			}
			const pod::Vector3f nearest = closest( p, a, b, c );
			const pod::Vector3f away = p - nearest;
			const float d2 = limen::vector::dot( away, away );
			if ( d2 > band2 ) continue;
			const float d = std::sqrt( d2 );
			// behind a model's triangle is inside only within a voxel of it: a model is a shell (a sign, a card, a prop's open back), and the
			// band behind it was a solid slab to rays and probes; the world's brushes are closed, all behind them is inside
			const bool behind = limen::vector::dot( n, away ) < 0 && ( triangle.lightmap >= 0 || d <= vs );
			const int16_t q = int16_t( std::lround( ( behind ? -d : d ) / band * SCALE ) );

			if ( !brick ) brick = &this->obtain( { cx, cy, cz } );
			auto& voxel = brick->voxels[x + BRICK_SIZE * ( y + BRICK_SIZE * z )];
			if ( !replaces( q, voxel.distance ) ) continue;
			if ( voxel.distance == VOXEL_UNKNOWN ) ++this->m_known;
			voxel.distance = q;
			voxel.material = uint16_t( std::min<uint32_t>( triangle.material, 0xFFFF ) );
			voxel.normal = packed;
			voxel.lightmap = 0; voxel.s = 0; voxel.t = 0;
			if ( hasLightmap ) {
				const pod::Vector3f e2 = nearest - a;
				const float d20 = limen::vector::dot( e2, e0 ), d21 = limen::vector::dot( e2, e1 );
				const float v = ( d11 * d20 - d01 * d21 ) / denominator, w = ( d00 * d21 - d01 * d20 ) / denominator, u = 1.0f - v - w;
				const float s = u * triangle.st[0].x + v * triangle.st[1].x + w * triangle.st[2].x, t = u * triangle.st[0].y + v * triangle.st[1].y + w * triangle.st[2].y;
				voxel.lightmap = uint16_t( std::min<int64_t>( int64_t( triangle.lightmap ) + 1, 0xFFFF ) );
				voxel.s = uint16_t( std::lround( std::clamp( s, 0.0f, 1.0f ) * 65535.0f ) );
				voxel.t = uint16_t( std::lround( std::clamp( t, 0.0f, 1.0f ) * 65535.0f ) );
			}
		}
	}
}
#endif
