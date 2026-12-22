// a lightmap page's layout (limen::mesh::unwrap): charts unfolded over joined faces, each turned to its smallest rectangle, packed by their shapes at the most
// texels a unit that fit
#include <limen/utils/mesh/unwrap.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/thread/thread.h>
#include <algorithm>
#include <cmath>
#include <climits>

namespace {
	typedef pod::Vector3f V3;
	typedef pod::Vector2f V2;

	inline float cross2( const V2& o, const V2& a, const V2& b ) { return ( a.x - o.x ) * ( b.y - o.y ) - ( a.y - o.y ) * ( b.x - o.x ); }

	// two triangles' insides meet (along an edge or at a corner is not meeting): no axis of their edges parts them by more than `tolerance`
	bool overlaps( const V2* a, const V2* b, float tolerance ) {
		const V2* both[2] = { a, b };
		for ( int t = 0; t < 2; ++t ) for ( int e = 0; e < 3; ++e ) {
			const V2& p = both[t][e];
			const V2& q = both[t][( e + 1 ) % 3];
			const V2 axis = { p.y - q.y, q.x - p.x };
			const float length = std::sqrt( axis.x * axis.x + axis.y * axis.y );
			if ( length <= 0 ) continue;
			float minA = INFINITY, maxA = -INFINITY, minB = INFINITY, maxB = -INFINITY;
			for ( int i = 0; i < 3; ++i ) {
				const float da = axis.x * a[i].x + axis.y * a[i].y, db = axis.x * b[i].x + axis.y * b[i].y;
				minA = std::min( minA, da ); maxA = std::max( maxA, da );
				minB = std::min( minB, db ); maxB = std::max( maxB, db );
			}
			if ( maxA <= minB + tolerance * length || maxB <= minA + tolerance * length ) return false;
		}
		return true;
	}

	// a chart's triangles by where they are on its plane, for what a face to be added may lie over: a few are looked at all, more by the cells they are in
	struct Cells {
		float size = 0;
		limen::stl::unordered_map<uint64_t, limen::stl::vector<uint32_t>> cells;
		limen::stl::vector<uint32_t> loose; // (before there are cells, and the ones too big for them)
		bool gridded = false;

		static uint64_t keyOf( int64_t x, int64_t y ) { return ( (uint64_t) (uint32_t) x << 32 ) | (uint64_t) (uint32_t) y; }
		void clear() { cells.clear(); loose.clear(); gridded = false; }
		template<typename F> void span( const V2* tri, F&& f ) const {
			const float x0 = std::min( { tri[0].x, tri[1].x, tri[2].x } ), x1 = std::max( { tri[0].x, tri[1].x, tri[2].x } );
			const float y0 = std::min( { tri[0].y, tri[1].y, tri[2].y } ), y1 = std::max( { tri[0].y, tri[1].y, tri[2].y } );
			const int64_t cx0 = (int64_t) std::floor( x0 / size ), cx1 = (int64_t) std::floor( x1 / size );
			const int64_t cy0 = (int64_t) std::floor( y0 / size ), cy1 = (int64_t) std::floor( y1 / size );
			if ( ( cx1 - cx0 + 1 ) * ( cy1 - cy0 + 1 ) > 64 ) { f( -1, -1, false ); return; }
			for ( int64_t x = cx0; x <= cx1; ++x ) for ( int64_t y = cy0; y <= cy1; ++y ) f( x, y, true );
		}
		void insert( uint32_t triangle, const V2* tri ) {
			if ( !gridded ) { loose.emplace_back( triangle ); return; }
			span( tri, [&]( int64_t x, int64_t y, bool fits ) {
				if ( fits ) cells[keyOf( x, y )].emplace_back( triangle );
				else loose.emplace_back( triangle );
			});
		}
	};
}

bool limen::mesh::unwrap( const limen::stl::vector<pod::Vector3f>& corners, const pod::Unwrap::Settings& settings, pod::Unwrap& out ) {
	const size_t triangles = corners.size() / 3;
	out = {};
	out.sts.assign( triangles * 3, V2{} );
	out.charts.assign( triangles, 0 );
	if ( triangles == 0 ) return true;

	// its scale: what is the same place, what is no area, what is touching
	V3 lo = corners.front(), hi = corners.front();
	for ( const auto& p : corners ) {
		lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ), std::min( lo.z, p.z ) };
		hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ), std::max( hi.z, p.z ) };
	}
	const float scale = std::max( limen::vector::norm( hi - lo ), 1.0e-6f );
	const float weld = scale * 1.0e-6f;
	const float touching = scale * 1.0e-5f;

	// corners welded by where they are (a vertex split for its normals or its UVs is one place)
	limen::stl::vector<uint32_t> welded( corners.size() );
	{
		struct Key { int64_t x, y, z; bool operator==( const Key& o ) const { return x == o.x && y == o.y && z == o.z; } };
		limen::stl::unordered_map<Key, uint32_t> places;
		places.reserve( corners.size() );
		for ( size_t i = 0; i < corners.size(); ++i ) {
			const Key key = { std::llround( corners[i].x / weld ), std::llround( corners[i].y / weld ), std::llround( corners[i].z / weld ) };
			welded[i] = places.emplace( key, (uint32_t) places.size() ).first->second;
		}
	}

	// each face's normal and area
	limen::stl::vector<V3> normals( triangles );
	limen::stl::vector<float> areas( triangles );
	const float none = scale * scale * 1.0e-12f;
	for ( size_t t = 0; t < triangles; ++t ) {
		const V3 n = limen::vector::cross( corners[t * 3 + 1] - corners[t * 3], corners[t * 3 + 2] - corners[t * 3] );
		const float l = limen::vector::norm( n );
		areas[t] = l * 0.5f;
		normals[t] = l > 0 ? V3{ n.x / l, n.y / l, n.z / l } : V3{};
	}
	auto degenerate = [&]( size_t t ) { return areas[t] <= none || welded[t * 3] == welded[t * 3 + 1] || welded[t * 3 + 1] == welded[t * 3 + 2] || welded[t * 3] == welded[t * 3 + 2]; };

	// the faces each shares an edge with (an edge of more than eight faces joins none of them: a fan of clutter, not a surface)
	limen::stl::vector<uint32_t> offsets( triangles + 1, 0 ), neighbours;
	{
		limen::stl::vector<std::pair<uint64_t, uint32_t>> edges;
		edges.reserve( triangles * 3 );
		for ( size_t t = 0; t < triangles; ++t ) for ( int e = 0; e < 3; ++e ) {
			const uint32_t a = welded[t * 3 + e], b = welded[t * 3 + ( e + 1 ) % 3];
			if ( a == b ) continue;
			edges.emplace_back( ( (uint64_t) std::min( a, b ) << 32 ) | std::max( a, b ), (uint32_t) t );
		}
		std::sort( edges.begin(), edges.end() );
		limen::stl::vector<std::pair<uint32_t, uint32_t>> pairs;
		for ( size_t i = 0; i < edges.size(); ) {
			size_t j = i;
			while ( j < edges.size() && edges[j].first == edges[i].first ) ++j;
			if ( j - i <= 8 ) for ( size_t a = i; a < j; ++a ) for ( size_t b = i; b < j; ++b ) if ( edges[a].second != edges[b].second ) pairs.emplace_back( edges[a].second, edges[b].second );
			i = j;
		}
		std::sort( pairs.begin(), pairs.end() );
		pairs.erase( std::unique( pairs.begin(), pairs.end() ), pairs.end() );
		neighbours.reserve( pairs.size() );
		for ( const auto& p : pairs ) { ++offsets[p.first + 1]; neighbours.emplace_back( p.second ); }
		for ( size_t t = 0; t < triangles; ++t ) offsets[t + 1] += offsets[t];
	}

	// charts: grown from the biggest face not yet in one over the faces it joins, each laid flat against the one it joins (unfolded about their edge: its
	// shape as it is, so what curves one way, a column, an arch, a curtain, lies flat whole), up to a crease sharper than `angle`, a face whose corner is
	// already somewhere else in the chart (it curves two ways), or one over another
	const float creased = std::cos( std::clamp( settings.angle, 0.0f, 179.0f ) * 3.14159265f / 180.0f );
	limen::stl::vector<int32_t> chartOf( triangles, -1 );
	limen::stl::vector<V2> planar( triangles * 3 );
	size_t charts = 0;
	limen::stl::vector<uint32_t> order( triangles );
	for ( size_t t = 0; t < triangles; ++t ) order[t] = (uint32_t) t;
	std::stable_sort( order.begin(), order.end(), [&]( uint32_t a, uint32_t b ) { return areas[a] > areas[b]; } );

	// (how much longer or shorter than it is a side of a face may lie, joined to corners that are already placed: what curves two ways, cloth, a dome, lies
	// flat as far as that)
	constexpr float STRETCH = 0.1f;
	// (where a welded corner lies in the chart being grown, when `placedIn` holds that chart)
	size_t places = 0;
	for ( const uint32_t w : welded ) places = std::max<size_t>( places, w + 1 );
	limen::stl::vector<V2> placed( places );
	limen::stl::vector<int32_t> placedIn( places, -1 );

	// where a face's third corner lies, laid against its edge a-b where they are: its own lengths, on the side that keeps its winding
	auto unfold = [&]( size_t t, int ka, int kb, const V2& a2, const V2& b2 ) {
		const int kc = 3 - ka - kb;
		const V3 A = corners[t * 3 + ka], B = corners[t * 3 + kb], C = corners[t * 3 + kc];
		const V3 e = B - A;
		const float l = limen::vector::norm( e );
		const float along = l > 0 ? limen::vector::dot( C - A, e ) / l : 0;
		const V3 off = C - A - V3{ e.x * along / l, e.y * along / l, e.z * along / l };
		const float h = limen::vector::norm( off );
		const V2 d = { b2.x - a2.x, b2.y - a2.y };
		const float d2 = std::sqrt( d.x * d.x + d.y * d.y );
		const V2 u = d2 > 0 ? V2{ d.x / d2, d.y / d2 } : V2{ 1, 0 };
		const float s = l > 0 ? along / l * d2 : 0;
		V2 tri[3];
		tri[ka] = a2; tri[kb] = b2;
		tri[kc] = { a2.x + u.x * s - u.y * h, a2.y + u.y * s + u.x * h };
		if ( cross2( tri[0], tri[1], tri[2] ) < 0 ) tri[kc] = { a2.x + u.x * s + u.y * h, a2.y + u.y * s - u.x * h };
		return tri[kc];
	};

	Cells cells;
	limen::stl::vector<uint32_t> members, queue, stamps( triangles, 0 );
	uint32_t stamp = 0;
	double memberArea = 0;
	for ( const uint32_t seed : order ) {
		if ( chartOf[seed] != -1 || degenerate( seed ) ) continue;
		const int32_t chart = (int32_t) charts++;

		cells.clear();
		members.clear();
		queue.clear();
		memberArea = 0;
		auto add = [&]( uint32_t t ) {
			chartOf[t] = chart;
			for ( int k = 0; k < 3; ++k ) { placed[welded[t * 3 + k]] = planar[t * 3 + k]; placedIn[welded[t * 3 + k]] = chart; }
			members.emplace_back( t );
			queue.emplace_back( t );
			memberArea += std::abs( cross2( planar[t * 3], planar[t * 3 + 1], planar[t * 3 + 2] ) ) * 0.5;
			cells.insert( t, &planar[t * 3] );
			// (past a few, by cells about as big as its faces)
			if ( !cells.gridded && members.size() >= 32 ) {
				cells.size = std::max( (float) std::sqrt( memberArea / members.size() ) * 2.0f, touching * 4.0f );
				cells.gridded = true;
				cells.loose.clear();
				for ( const uint32_t m : members ) cells.insert( m, &planar[m * 3] );
			}
		};
		auto room = [&]( uint32_t t ) {
			const V2* tri = &planar[t * 3];
			++stamp;
			bool clear = true;
			auto test = [&]( uint32_t other ) {
				if ( !clear || stamps[other] == stamp ) return;
				stamps[other] = stamp;
				if ( overlaps( tri, &planar[other * 3], touching ) ) clear = false;
			};
			for ( const uint32_t other : cells.loose ) test( other );
			if ( !cells.gridded ) return clear;
			bool every = false;
			cells.span( tri, [&]( int64_t x, int64_t y, bool fits ) {
				if ( !fits ) { every = true; return; }
				auto it = cells.cells.find( Cells::keyOf( x, y ) );
				if ( it != cells.cells.end() ) for ( const uint32_t other : it->second ) test( other );
			});
			if ( every ) for ( const uint32_t other : members ) test( other );
			return clear;
		};

		// (the first along its first edge)
		planar[seed * 3] = { 0, 0 };
		planar[seed * 3 + 1] = { limen::vector::norm( corners[seed * 3 + 1] - corners[seed * 3] ), 0 };
		planar[seed * 3 + 2] = unfold( seed, 0, 1, planar[seed * 3], planar[seed * 3 + 1] );
		add( seed );
		for ( size_t head = 0; head < queue.size(); ++head ) {
			const uint32_t t = queue[head];
			for ( uint32_t i = offsets[t]; i < offsets[t + 1]; ++i ) {
				const uint32_t next = neighbours[i];
				if ( chartOf[next] != -1 || degenerate( next ) ) continue;
				if ( limen::vector::dot( normals[next], normals[t] ) < creased ) continue;
				// (the edge they share: two of its corners already in the chart)
				int ka = -1, kb = -1;
				for ( int k = 0; k < 3; ++k ) if ( placedIn[welded[next * 3 + k]] == chart ) { if ( ka < 0 ) ka = k; else if ( kb < 0 ) kb = k; }
				if ( kb < 0 ) continue;
				const int kc = 3 - ka - kb;
				const V2 c2 = unfold( next, ka, kb, placed[welded[next * 3 + ka]], placed[welded[next * 3 + kb]] );
				planar[next * 3 + ka] = placed[welded[next * 3 + ka]];
				planar[next * 3 + kb] = placed[welded[next * 3 + kb]];
				planar[next * 3 + kc] = placedIn[welded[next * 3 + kc]] == chart ? placed[welded[next * 3 + kc]] : c2;
				if ( placedIn[welded[next * 3 + kc]] == chart ) {
					// (its third corner is in the chart too, where it lies: it takes the face's sides as they are there, if they are near enough what they are)
					bool near = true;
					for ( int e = 0; e < 3 && near; ++e ) {
						const V2& p = planar[next * 3 + e];
						const V2& q = planar[next * 3 + ( e + 1 ) % 3];
						const float flat = std::sqrt( ( q.x - p.x ) * ( q.x - p.x ) + ( q.y - p.y ) * ( q.y - p.y ) );
						const float real = limen::vector::norm( corners[next * 3 + ( e + 1 ) % 3] - corners[next * 3 + e] );
						near = std::abs( flat - real ) <= real * STRETCH + touching;
					}
					if ( !near ) continue;
				}
				if ( cross2( planar[next * 3], planar[next * 3 + 1], planar[next * 3 + 2] ) <= 0 ) continue; // (turned over)
				if ( !room( next ) ) continue;
				add( next );
			}
		}
	}
	// faces of no area: of a chart they touch, where its corners are (one it has not, at one it has), else one of their own
	for ( size_t t = 0; t < triangles; ++t ) {
		if ( chartOf[t] != -1 ) continue;
		int32_t chart = -1;
		for ( uint32_t i = offsets[t]; i < offsets[t + 1] && chart == -1; ++i ) chart = chartOf[neighbours[i]];
		if ( chart == -1 ) chart = (int32_t) charts++;
		chartOf[t] = chart;
		// (in a chart of their own, as they are along their longest side)
		V2 any = {};
		bool found = false;
		for ( int k = 0; k < 3; ++k ) if ( placedIn[welded[t * 3 + k]] == chart ) { any = placed[welded[t * 3 + k]]; found = true; break; }
		for ( int k = 0; k < 3; ++k ) {
			if ( placedIn[welded[t * 3 + k]] == chart ) planar[t * 3 + k] = placed[welded[t * 3 + k]];
			else if ( found ) planar[t * 3 + k] = any;
			else planar[t * 3 + k] = { limen::vector::norm( corners[t * 3 + k] - corners[t * 3] ), 0 };
		}
	}
	out.count = (uint32_t) charts;
	for ( size_t t = 0; t < triangles; ++t ) out.charts[t] = (uint32_t) chartOf[t];

	// each chart turned to its smallest rectangle (an edge of its outline along a side), wider than tall, at its corner
	limen::stl::vector<uint32_t> firsts( charts + 1, 0 ), byChart( triangles );
	for ( size_t t = 0; t < triangles; ++t ) ++firsts[chartOf[t] + 1];
	for ( size_t c = 0; c < charts; ++c ) firsts[c + 1] += firsts[c];
	{
		limen::stl::vector<uint32_t> at( firsts.begin(), firsts.end() - 1 );
		for ( size_t t = 0; t < triangles; ++t ) byChart[at[chartOf[t]]++] = (uint32_t) t;
	}
	limen::stl::vector<V2> extents( charts );
	{
		limen::stl::vector<V2> points, hull;
		for ( size_t c = 0; c < charts; ++c ) {
			points.clear();
			for ( uint32_t i = firsts[c]; i < firsts[c + 1]; ++i ) for ( int k = 0; k < 3; ++k ) points.emplace_back( planar[byChart[i] * 3 + k] );
			std::sort( points.begin(), points.end(), []( const V2& a, const V2& b ) { return a.x < b.x || ( a.x == b.x && a.y < b.y ); } );
			points.erase( std::unique( points.begin(), points.end(), []( const V2& a, const V2& b ) { return a.x == b.x && a.y == b.y; } ), points.end() );
			// (its outline: a monotone chain)
			hull.clear();
			if ( points.size() < 3 ) hull = points;
			else {
				hull.resize( points.size() * 2 );
				size_t k = 0;
				for ( size_t i = 0; i < points.size(); ++i ) {
					while ( k >= 2 && cross2( hull[k - 2], hull[k - 1], points[i] ) <= 0 ) --k;
					hull[k++] = points[i];
				}
				for ( size_t i = points.size() - 1, t = k + 1; i > 0; --i ) {
					while ( k >= t && cross2( hull[k - 2], hull[k - 1], points[i - 1] ) <= 0 ) --k;
					hull[k++] = points[i - 1];
				}
				hull.resize( k - 1 );
			}
			V2 axis = { 1, 0 };
			float best = INFINITY;
			const size_t edges = hull.size() < 2 ? 0 : hull.size();
			const size_t step = std::max<size_t>( 1, edges / 256 );
			for ( size_t e = 0; e < edges; e += step ) {
				V2 d = { hull[( e + 1 ) % hull.size()].x - hull[e].x, hull[( e + 1 ) % hull.size()].y - hull[e].y };
				const float l = std::sqrt( d.x * d.x + d.y * d.y );
				if ( l <= 0 ) continue;
				d = { d.x / l, d.y / l };
				float u0 = INFINITY, u1 = -INFINITY, v0 = INFINITY, v1 = -INFINITY;
				for ( const auto& p : hull ) {
					const float u = p.x * d.x + p.y * d.y, v = p.y * d.x - p.x * d.y;
					u0 = std::min( u0, u ); u1 = std::max( u1, u ); v0 = std::min( v0, v ); v1 = std::max( v1, v );
				}
				const float area = ( u1 - u0 ) * ( v1 - v0 );
				if ( area < best * 0.999f ) { best = area; axis = d; }
			}
			float u0 = INFINITY, u1 = -INFINITY, v0 = INFINITY, v1 = -INFINITY;
			for ( uint32_t i = firsts[c]; i < firsts[c + 1]; ++i ) for ( int k = 0; k < 3; ++k ) {
				auto& p = planar[byChart[i] * 3 + k];
				p = { p.x * axis.x + p.y * axis.y, p.y * axis.x - p.x * axis.y };
				u0 = std::min( u0, p.x ); u1 = std::max( u1, p.x ); v0 = std::min( v0, p.y ); v1 = std::max( v1, p.y );
			}
			const bool turned = v1 - v0 > u1 - u0;
			for ( uint32_t i = firsts[c]; i < firsts[c + 1]; ++i ) for ( int k = 0; k < 3; ++k ) {
				auto& p = planar[byChart[i] * 3 + k];
				p = turned ? V2{ p.y - v0, u1 - p.x } : V2{ p.x - u0, p.y - v0 };
			}
			extents[c] = turned ? V2{ v1 - v0, u1 - u0 } : V2{ u1 - u0, v1 - v0 };
		}
	}

	// packed by their shapes: each chart the texels its faces touch (its edges' centres on its edges: a texel more than its span each way) and `padding`
	// past them to the right and down (no two charts' texels side by side or corner to corner: what fills between them after is each one's own), tallest
	// first, each at the first place along the page's rows where it meets none before it (so the small ones go in what the big ones leave)
	const int32_t resolution = (int32_t) std::max<uint32_t>( settings.resolution, 1 );
	const int32_t padding = (int32_t) settings.padding;
	struct Mask { int32_t nw = 0, nh = 0, w = 0, h = 0, words = 0, run = 1; limen::stl::vector<uint64_t> bits; limen::stl::vector<int32_t> counts, runs, order; int32_t x = 0, y = 0; };
	// (a pack at a density: its charts' masks (where each went, when it fit), its page and what it knows of the page's rows)
	struct Attempt { float density = 0; bool fit = false; limen::stl::vector<Mask> masks; limen::stl::vector<uint64_t> page; limen::stl::vector<int32_t> spare, longest, needs; limen::stl::vector<uint32_t> sorted; };
	const float inset = 1.0f / 256.0f; // (a rasterizer's step: its edge texels' centres are its, by any rule)
	auto spans = [&]( float density, size_t c, int32_t& nw, int32_t& nh ) {
		// (under half a texel: one texel that way, its centre in the chart, which the bake's conservative surface pass draws)
		nw = (int32_t) std::lround( extents[c].x * density );
		nh = (int32_t) std::lround( extents[c].y * density );
	};
	// (where a chart's corner is in its texels: its span from its first texel's centre to its last's, just outside them, so they are drawn)
	auto texelOf = [&]( const Mask& m, size_t c, const V2& p ) {
		const float sx = extents[c].x > 0 ? ( m.nw + 2 * inset ) / extents[c].x : 0;
		const float sy = extents[c].y > 0 ? ( m.nh + 2 * inset ) / extents[c].y : 0;
		return V2{ 0.5f - inset + p.x * sx, 0.5f - inset + p.y * sy };
	};
	auto shape = [&]( Mask& m, size_t c, float density ) {
		spans( density, c, m.nw, m.nh );
		const int32_t cw = m.nw + 1, ch = m.nh + 1;
		limen::stl::vector<uint8_t> touched( (size_t) cw * ch, 0 );
		for ( uint32_t i = firsts[c]; i < firsts[c + 1]; ++i ) {
			const uint32_t t = byChart[i];
			const V2 q[3] = { texelOf( m, c, planar[t * 3] ), texelOf( m, c, planar[t * 3 + 1] ), texelOf( m, c, planar[t * 3 + 2] ) };
			const bool flat = cross2( q[0], q[1], q[2] ) <= 0;
			const int32_t x0 = std::clamp( (int32_t) std::floor( std::min( { q[0].x, q[1].x, q[2].x } ) ), (int32_t) 0, cw - 1 ), x1 = std::clamp( (int32_t) std::floor( std::max( { q[0].x, q[1].x, q[2].x } ) ), (int32_t) 0, cw - 1 );
			const int32_t y0 = std::clamp( (int32_t) std::floor( std::min( { q[0].y, q[1].y, q[2].y } ) ), (int32_t) 0, ch - 1 ), y1 = std::clamp( (int32_t) std::floor( std::max( { q[0].y, q[1].y, q[2].y } ) ), (int32_t) 0, ch - 1 );
			for ( int32_t y = y0; y <= y1; ++y ) for ( int32_t x = x0; x <= x1; ++x ) {
				bool in = true;
				// (a texel touches it unless one of its edges has the texel wholly outside)
				for ( int e = 0; e < 3 && in && !flat; ++e ) {
					const V2& a = q[e]; const V2& b = q[( e + 1 ) % 3];
					const float nx = b.y - a.y, ny = a.x - b.x;
					const float cx = nx > 0 ? (float) x : (float) x + 1, cy = ny > 0 ? (float) y : (float) y + 1;
					if ( nx * ( cx - a.x ) + ny * ( cy - a.y ) > 0 ) in = false;
				}
				if ( in ) touched[(size_t) y * cw + x] = 1;
			}
		}
		m.w = cw + padding; m.h = ch + padding; m.words = ( m.w + 63 ) / 64;
		m.bits.assign( (size_t) m.h * m.words, 0 );
		m.counts.assign( m.h, 0 );
		for ( int32_t y = 0; y < ch; ++y ) for ( int32_t x = 0; x < cw; ++x ) {
			if ( !touched[(size_t) y * cw + x] ) continue;
			for ( int32_t dy = 0; dy <= padding; ++dy ) for ( int32_t dx = 0; dx <= padding; ++dx ) {
				const int32_t bx = x + dx, by = y + dy;
				m.bits[(size_t) by * m.words + bx / 64] |= (uint64_t) 1 << ( bx % 64 );
			}
		}
		// (its first row's first run of texels: where it can go has a free run as long)
		int32_t first = 0;
		for ( int32_t k = 0; k < m.words; ++k ) if ( m.bits[k] ) { first = k * 64 + __builtin_ctzll( m.bits[k] ); break; }
		m.run = 0;
		for ( int32_t x = first; x < m.w && ( m.bits[x / 64] >> ( x % 64 ) & 1 ); ++x ) ++m.run;
		for ( int32_t y = 0; y < m.h; ++y ) for ( int32_t k = 0; k < m.words; ++k ) m.counts[y] += __builtin_popcountll( m.bits[(size_t) y * m.words + k] );
		// (each row's longest run: a place for it has a free run as long under each; and its rows spread, its ends, its middle, its quarters, and so on, as
		// what it meets of the page's is most often a chart along a few of them, anywhere)
		m.runs.assign( m.h, 0 );
		for ( int32_t y = 0; y < m.h; ++y ) {
			int32_t run = 0;
			for ( int32_t x = 0; x < m.w; ++x ) { run = ( m.bits[(size_t) y * m.words + x / 64] >> ( x % 64 ) & 1 ) ? run + 1 : 0; m.runs[y] = std::max( m.runs[y], run ); }
		}
		m.order.clear();
		if ( m.h > 0 ) m.order.emplace_back( 0 );
		if ( m.h > 1 ) m.order.emplace_back( m.h - 1 );
		for ( int32_t step = 1 << 30; step >= 1; step >>= 1 ) for ( int32_t y = step; y < m.h - 1; y += step * 2 ) m.order.emplace_back( y );
		m.order.erase( std::remove_if( m.order.begin(), m.order.end(), [&]( int32_t y ) { return m.counts[y] == 0; } ), m.order.end() );
	};

	const int32_t pageWords = ( resolution + 63 ) / 64 + 1; // (a word past each row: what a mask reads beyond its last is nothing)
	// (each chart's shape at a density, a share of them a worker when it is not one itself; and how many texels they are)
	auto shapes = [&]( Attempt& at, float density, bool threads ) {
		at.masks.resize( charts );
		if ( threads && limen::thread::available() > 0 ) {
			auto tasks = limen::thread::schedule( charts > 256 );
			const size_t share = std::max<size_t>( 64, charts / 32 );
			for ( size_t from = 0; from < charts; from += share ) tasks.queue( [&, from]{ for ( size_t c = from; c < std::min( charts, from + share ); ++c ) shape( at.masks[c], c, density ); } );
			limen::thread::execute( tasks );
		} else for ( size_t c = 0; c < charts; ++c ) shape( at.masks[c], c, density );
		double texels = 0;
		for ( const auto& m : at.masks ) for ( const int32_t n : m.counts ) texels += n;
		return texels;
	};
	// (the page's rows: its free texels a row, `spare`; each row's longest run of them, `longest`; the shortest first run of the charts from each on in the
	// order they are packed, `needs`)
	auto pack = [&]( Attempt& at, float density, bool threads ) {
		auto& masks = at.masks; auto& page = at.page; auto& spare = at.spare; auto& longest = at.longest; auto& needs = at.needs; auto& sorted = at.sorted;
		shapes( at, density, threads );
		sorted.resize( charts );
		for ( size_t c = 0; c < charts; ++c ) if ( masks[c].w > resolution || masks[c].h > resolution ) return false;
		for ( size_t c = 0; c < charts; ++c ) sorted[c] = (uint32_t) c;
		std::sort( sorted.begin(), sorted.end(), [&]( uint32_t a, uint32_t b ) { return masks[a].h != masks[b].h ? masks[a].h > masks[b].h : masks[a].w != masks[b].w ? masks[a].w > masks[b].w : a < b; } );
		page.assign( (size_t) resolution * pageWords, 0 );
		spare.assign( resolution, resolution );
		longest.assign( resolution, resolution );
		needs.assign( charts + 1, INT_MAX );
		for ( size_t i = charts; i-- > 0; ) needs[i] = std::min( needs[i + 1], masks[sorted[i]].run );
		int32_t top = 0;
		auto bitsAt = [&]( const uint64_t* row, int32_t at ) {
			const int32_t w = at >> 6, s = at & 63;
			return s ? ( row[w] >> s ) | ( row[w + 1] << ( 64 - s ) ) : row[w];
		};
		// (the first of its texels that is on one taken at x, y: its row and its column in the mask, or a row of -1 when none is)
		auto collide = [&]( const Mask& m, int32_t x, int32_t y, int32_t& column ) -> int32_t {
			for ( const int32_t r : m.order ) {
				const uint64_t* row = &page[(size_t) ( y + r ) * pageWords];
				for ( int32_t k = 0; k < m.words; ++k ) {
					const uint64_t bits = m.bits[(size_t) r * m.words + k];
					const uint64_t hit = bits ? bitsAt( row, x + k * 64 ) & bits : 0;
					if ( hit ) { column = k * 64 + __builtin_ctzll( hit ); return r; }
				}
			}
			return -1;
		};
		// (the first texel of a row at or past `at` that is free, or taken, or the row's end)
		auto next = [&]( const uint64_t* row, int32_t at, bool taken ) {
			for ( int32_t w = at >> 6; w * 64 < resolution; ++w ) {
				uint64_t bits = taken ? row[w] : ~row[w];
				if ( w == ( at >> 6 ) ) bits &= ~0ull << ( at & 63 );
				if ( bits ) return std::min( resolution, w * 64 + __builtin_ctzll( bits ) );
			}
			return resolution;
		};
		auto measure = [&]( int32_t y ) {
			const uint64_t* row = &page[(size_t) y * pageWords];
			int32_t most = 0;
			for ( int32_t at = next( row, 0, false ); at < resolution; ) {
				const int32_t end = next( row, at, true );
				most = std::max( most, end - at );
				at = end < resolution ? next( row, end, false ) : resolution;
			}
			longest[y] = most;
		};
		// (where the last chart of a shape went: one of the same shape cannot go before it, the page only fills)
		limen::stl::unordered_map<uint64_t, std::pair<int32_t, int32_t>> after;
		for ( size_t i = 0; i < charts; ++i ) {
			auto& m = masks[sorted[i]];
			const uint64_t key = limen::algo::fnv1a<uint64_t>( m.bits, limen::algo::fnv1a<uint64_t>( (uint64_t) m.w << 32 | (uint32_t) m.h ) );
			const auto was = after.find( key );
			const int32_t fromY = was != after.end() ? was->second.first : 0, fromX = was != after.end() ? was->second.second : 0;
			while ( top < resolution && longest[top] < needs[i] ) ++top;
			bool put = false;
			for ( int32_t y = std::max( top, fromY ); y + m.h <= resolution && !put; ++y ) {
				bool room = longest[y] >= m.run;
				for ( size_t k = 0; k < m.order.size() && room; ++k ) { const int32_t r = m.order[k]; room = longest[y + r] >= m.runs[r] && spare[y + r] >= m.counts[r]; }
				if ( !room ) continue;
				// (from the left: where it meets a taken texel, on to where that texel of it would be on the next free one of that row, as every place
				// between has it on a taken one)
				for ( int32_t x = y == fromY ? fromX : 0; x + m.w <= resolution; ) {
					int32_t column = 0;
					const int32_t r = collide( m, x, y, column );
					if ( r >= 0 ) {
						x = std::max( x + 1, next( &page[(size_t) ( y + r ) * pageWords], x + column + 1, false ) - column );
						continue;
					}
					m.x = x; m.y = y; put = true;
					for ( int32_t r = 0; r < m.h; ++r ) {
						uint64_t* to = &page[(size_t) ( y + r ) * pageWords];
						for ( int32_t k = 0; k < m.words; ++k ) {
							const uint64_t bits = m.bits[(size_t) r * m.words + k];
							if ( !bits ) continue;
							const int32_t from = x + k * 64, w = from >> 6, s = from & 63;
							to[w] |= bits << s;
							if ( s ) to[w + 1] |= bits >> ( 64 - s );
						}
						spare[y + r] -= m.counts[r];
						measure( y + r );
					}
					break;
				}
			}
			if ( !put ) return false;
			after[key] = { m.y, m.x };
		}
		return true;
	};

	double area = 0;
	for ( size_t t = 0; t < triangles; ++t ) area += areas[t];
	Attempt best;
	float density = settings.texelsPerUnit;
	if ( density > 0 ) {
		if ( !pack( best, density, true ) ) return false;
	} else {
		// the most that fits: aimed between where its charts' masks would be as many texels as the page (more cannot fit) and where they would be 85% of it
		// (a pack seldom leaves more between them), by their texels at one density (a texel a face's square of a texel, and its edges' a texel along them
		// each), then narrowed in rounds of densities packed side by side, one a worker, to a two hundredth
		const double page = (double) resolution * resolution;
		const float full = (float) std::sqrt( page / std::max( area, 1.0e-12 ) );
		float lo = full * 0.85f, hi = full;
		{
			Attempt probe;
			const double edges = std::max( 0.0, shapes( probe, lo, true ) - area * lo * lo ) / lo;
			auto at = [&]( double fill ) { return (float) ( ( -edges + std::sqrt( edges * edges + 4.0 * area * fill * page ) ) / ( 2.0 * area ) ); };
			lo = at( 0.85 ); hi = at( 1.02 );
		}
		const size_t side = std::max<size_t>( limen::thread::available(), 1 );
		float least = 0, most = hi;
		for ( int round = 0; round < 16 && ( least <= 0 || most / least > 1.005f ); ++round ) {
			// (the first round from `lo` up, a later one between the most that fit and the least that did not; none fit yet: from under the least that did not)
			limen::stl::vector<Attempt> attempts( side );
			if ( least > 0 ) for ( size_t k = 0; k < side; ++k ) attempts[k].density = least * std::pow( most / least, float( k + 1 ) / float( side + 1 ) );
			else {
				const float from = round == 0 ? lo : most * 0.85f;
				for ( size_t k = 0; k < side; ++k ) attempts[k].density = from * std::pow( most / from, float( k ) / float( side ) );
			}
			auto tasks = limen::thread::schedule( limen::thread::available() > 0 );
			for ( auto& at : attempts ) tasks.queue( [&]{ at.fit = pack( at, at.density, false ); } );
			limen::thread::execute( tasks );
			for ( auto& at : attempts ) {
				if ( at.fit && at.density > least ) { least = at.density; best = std::move( at ); }
				else if ( !at.fit && at.density < most ) most = at.density;
			}
			if ( least <= 0 && most < full * 1.0e-6f ) return false;
		}
		if ( least <= 0 || !best.fit ) return false;
		density = least;
	}
	// (the densest that fit, as it was laid out)
	const auto& masks = best.masks;
	out.texelsPerUnit = density;

	double filled = 0, covered = 0;
	for ( size_t c = 0; c < charts; ++c ) {
		const auto& m = masks[c];
		for ( const int32_t n : m.counts ) filled += n;
		for ( uint32_t i = firsts[c]; i < firsts[c + 1]; ++i ) {
			const uint32_t t = byChart[i];
			for ( int k = 0; k < 3; ++k ) {
				const V2 at = texelOf( m, c, planar[t * 3 + k] );
				out.sts[t * 3 + k] = { ( m.x + at.x ) / resolution, ( m.y + at.y ) / resolution };
			}
			covered += std::abs( cross2( out.sts[t * 3], out.sts[t * 3 + 1], out.sts[t * 3 + 2] ) ) * 0.5;
		}
	}
	out.filled = (float) ( filled / ( (double) resolution * resolution ) );
	out.covered = (float) covered;
	return true;
}
