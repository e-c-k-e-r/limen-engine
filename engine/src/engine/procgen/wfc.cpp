#include <limen/engine/procgen/wfc.h>

#include <algorithm>
#include <cmath>
#include <cstring>

uint32_t limen::wfc::TileSet::add( const Tile& tile ) {
	this->tiles.emplace_back( tile );
	return (uint32_t) this->tiles.size() - 1;
}
uint32_t limen::wfc::TileSet::add( const limen::stl::string& name, float weight, uint32_t px, uint32_t nx, uint32_t py, uint32_t ny, uint32_t pz, uint32_t nz ) {
	Tile tile; tile.name = name; tile.weight = weight;
	tile.sockets[PX] = px; tile.sockets[NX] = nx; tile.sockets[PY] = py; tile.sockets[NY] = ny; tile.sockets[PZ] = pz; tile.sockets[NZ] = nz;
	return this->add( tile );
}
limen::stl::vector<uint32_t> limen::wfc::TileSet::rotated( uint32_t index ) {
	limen::stl::vector<uint32_t> added;
	if ( index >= this->tiles.size() ) return added;
	const Tile base = this->tiles[index];
	Tile turned = base;
	for ( uint8_t k = 1; k < 4; ++k ) {
		Tile next = turned;
		next.sockets[PZ] = turned.sockets[PX]; next.sockets[NX] = turned.sockets[PZ]; next.sockets[NZ] = turned.sockets[NX]; next.sockets[PX] = turned.sockets[NZ];
		turned = next;
		bool same = false;
		for ( auto& other : this->tiles ) {
			if ( ( other.source == (int32_t) index || &other == &this->tiles[index] ) && std::memcmp( other.sockets, turned.sockets, sizeof( turned.sockets ) ) == 0 ) { same = true; break; }
		}
		if ( same ) continue;
		Tile tile = turned;
		tile.name = FMT_FORMAT( "{}.r{}", base.name, k );
		tile.rotation = uint8_t( ( base.rotation + k ) % 4 );
		tile.source = (int32_t) index;
		added.emplace_back( this->add( tile ) );
	}
	return added;
}
bool limen::wfc::TileSet::fits( uint32_t a, Side side, uint32_t b ) const {
	return a < this->tiles.size() && b < this->tiles.size() && this->tiles[a].sockets[side] == this->tiles[b].sockets[side ^ 1];
}

limen::wfc::Solver::Solver( const TileSet& tiles, const Settings& settings ) : m_set( tiles ), m_settings( settings ) {
	m_settings.width = std::max<int32_t>( m_settings.width, 1 ); m_settings.height = std::max<int32_t>( m_settings.height, 1 ); m_settings.depth = std::max<int32_t>( m_settings.depth, 1 );
	m_cells = size_t( m_settings.width ) * m_settings.height * m_settings.depth;
	const size_t count = tiles.tiles.size();
	m_words = std::max<size_t>( ( count + 63 ) / 64, 1 );
	m_state = settings.seed ? settings.seed : 0x9E3779B97F4A7C15ull;
	m_compatible.assign( count * 6 * m_words, 0 );
	for ( size_t t = 0; t < count; ++t )
		for ( uint8_t side = 0; side < 6; ++side )
			for ( size_t o = 0; o < count; ++o )
				if ( tiles.fits( (uint32_t) t, (Side) side, (uint32_t) o ) ) m_compatible[( t * 6 + side ) * m_words + o / 64] |= 1ull << ( o % 64 );
	m_domain.assign( m_cells * m_words, 0 );
	for ( size_t c = 0; c < m_cells; ++c ) for ( size_t t = 0; t < count; ++t ) m_domain[c * m_words + t / 64] |= 1ull << ( t % 64 );
	m_count.assign( m_cells, 0 ); m_sum.assign( m_cells, 0.0 ); m_sumLog.assign( m_cells, 0.0 ); m_queued.assign( m_cells, 0 );
	for ( size_t c = 0; c < m_cells; ++c ) measure( c );
	m_baseline = m_domain;
}
uint64_t limen::wfc::Solver::next() {
	uint64_t z = ( m_state += 0x9E3779B97F4A7C15ull );
	z = ( z ^ ( z >> 30 ) ) * 0xBF58476D1CE4E5B9ull; z = ( z ^ ( z >> 27 ) ) * 0x94D049BB133111EBull;
	return z ^ ( z >> 31 );
}
bool limen::wfc::Solver::inside( int32_t x, int32_t y, int32_t z ) const { return 0 <= x && x < m_settings.width && 0 <= y && y < m_settings.height && 0 <= z && z < m_settings.depth; }
size_t limen::wfc::Solver::index( int32_t x, int32_t y, int32_t z ) const { return ( size_t( y ) * m_settings.depth + z ) * m_settings.width + x; }
void limen::wfc::Solver::measure( size_t cell ) {
	uint32_t count = 0; double sum = 0, sumLog = 0;
	for ( size_t w = 0; w < m_words; ++w ) {
		uint64_t bits = m_domain[cell * m_words + w];
		while ( bits ) {
			const size_t t = w * 64 + size_t( __builtin_ctzll( bits ) ); bits &= bits - 1;
			const double weight = std::max( (double) m_set.tiles[t].weight, 1.0e-6 );
			++count; sum += weight; sumLog += weight * std::log( weight );
		}
	}
	m_count[cell] = count; m_sum[cell] = sum; m_sumLog[cell] = sumLog;
}
bool limen::wfc::Solver::narrow( size_t cell, const uint64_t* allowed ) {
	bool changed = false, any = false;
	for ( size_t w = 0; w < m_words; ++w ) {
		const uint64_t was = m_domain[cell * m_words + w], now = was & allowed[w];
		changed = changed || now != was; any = any || now != 0;
		m_domain[cell * m_words + w] = now;
	}
	if ( !any ) return false;
	if ( changed ) { measure( cell ); if ( !m_queued[cell] ) { m_queued[cell] = 1; m_stack.emplace_back( cell ); } }
	return true;
}
bool limen::wfc::Solver::propagate() {
	static const int32_t D[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	limen::stl::vector<uint64_t> allowed( m_words );
	while ( !m_stack.empty() ) {
		const size_t cell = m_stack.back(); m_stack.pop_back(); m_queued[cell] = 0;
		const int32_t x = int32_t( cell % m_settings.width ), z = int32_t( ( cell / m_settings.width ) % m_settings.depth ), y = int32_t( cell / ( size_t( m_settings.width ) * m_settings.depth ) );
		for ( uint8_t side = 0; side < 6; ++side ) {
			const int32_t nx = x + D[side][0], ny = y + D[side][1], nz = z + D[side][2];
			if ( !inside( nx, ny, nz ) ) continue;
			std::fill( allowed.begin(), allowed.end(), 0ull );
			for ( size_t w = 0; w < m_words; ++w ) {
				uint64_t bits = m_domain[cell * m_words + w];
				while ( bits ) {
					const size_t t = w * 64 + size_t( __builtin_ctzll( bits ) ); bits &= bits - 1;
					for ( size_t k = 0; k < m_words; ++k ) allowed[k] |= m_compatible[( t * 6 + side ) * m_words + k];
				}
			}
			if ( !narrow( index( nx, ny, nz ), allowed.data() ) ) {
				for ( size_t c : m_stack ) m_queued[c] = 0;
				m_stack.clear();
				return false;
			}
		}
	}
	return true;
}
bool limen::wfc::Solver::allow( int32_t x, int32_t y, int32_t z, const limen::stl::vector<uint32_t>& tiles ) {
	if ( !inside( x, y, z ) ) return false;
	limen::stl::vector<uint64_t> mask( m_words, 0 );
	for ( uint32_t t : tiles ) if ( t < m_set.tiles.size() ) mask[t / 64] |= 1ull << ( t % 64 );
	const auto domain = m_domain, baseline = m_baseline; // put back where it does not fit
	bool ok = narrow( index( x, y, z ), mask.data() ) && propagate();
	if ( !ok ) {
		m_domain = domain; m_baseline = baseline;
		for ( size_t c = 0; c < m_cells; ++c ) measure( c );
		return false;
	}
	m_baseline = m_domain;
	return true;
}
bool limen::wfc::Solver::fix( int32_t x, int32_t y, int32_t z, uint32_t tile ) { return allow( x, y, z, { tile } ); }
void limen::wfc::Solver::reset() {
	m_domain = m_baseline;
	for ( size_t c = 0; c < m_cells; ++c ) measure( c );
	m_contradiction = false; ++m_attempt;
}
bool limen::wfc::Solver::step() {
	if ( m_contradiction ) return true;
	size_t best = m_cells; double least = 1.0e300;
	for ( size_t c = 0; c < m_cells; ++c ) {
		if ( m_count[c] <= 1 ) continue;
		const double entropy = std::log( m_sum[c] ) - m_sumLog[c] / m_sum[c] + double( next() >> 11 ) * ( 1.0e-6 / 9007199254740992.0 );
		if ( entropy < least ) { least = entropy; best = c; }
	}
	if ( best == m_cells ) return false;
	double pick = double( next() >> 11 ) / 9007199254740992.0 * m_sum[best];
	size_t chosen = m_set.tiles.size();
	bool done = false;
	for ( size_t w = 0; w < m_words && !done; ++w ) {
		uint64_t bits = m_domain[best * m_words + w];
		while ( bits ) {
			const size_t t = w * 64 + size_t( __builtin_ctzll( bits ) ); bits &= bits - 1;
			chosen = t; pick -= std::max( (double) m_set.tiles[t].weight, 1.0e-6 );
			if ( pick < 0 ) { done = true; break; }
		}
	}
	limen::stl::vector<uint64_t> mask( m_words, 0 ); mask[chosen / 64] |= 1ull << ( chosen % 64 );
	if ( !narrow( best, mask.data() ) || !propagate() ) m_contradiction = true;
	return true;
}
bool limen::wfc::Solver::run() {
	if ( m_set.tiles.empty() ) return false;
	for ( ;; ) {
		while ( step() ) {
			if ( !m_contradiction ) continue;
			if ( m_attempt + 1 >= m_settings.attempts ) return false;
			reset();
		}
		return true;
	}
}
int32_t limen::wfc::Solver::tile( int32_t x, int32_t y, int32_t z ) const {
	if ( !inside( x, y, z ) ) return -1;
	const size_t cell = index( x, y, z );
	if ( m_count[cell] != 1 ) return -1;
	for ( size_t w = 0; w < m_words; ++w ) if ( m_domain[cell * m_words + w] ) return int32_t( w * 64 + size_t( __builtin_ctzll( m_domain[cell * m_words + w] ) ) );
	return -1;
}
uint32_t limen::wfc::Solver::options( int32_t x, int32_t y, int32_t z ) const { return inside( x, y, z ) ? m_count[index( x, y, z )] : 0; }
