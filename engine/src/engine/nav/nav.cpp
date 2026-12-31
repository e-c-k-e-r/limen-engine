#include <limen/engine/nav/nav.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/unordered_map.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>

const limen::property::Table& limen::nav::World::Place::properties() {
	using Self = limen::nav::World::Place;
	static const auto table = limen::property::table<Self>( "place", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( rects, "rects", "rects [ x, z, width, depth ]" ),
	} );
	return table;
}
const limen::property::Table& limen::nav::World::House::properties() {
	using Self = limen::nav::World::House;
	static const auto table = limen::property::table<Self>( "house", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( yaw, "yaw", "facing, degrees" ),
		LIMEN_PROPERTY( furniture, "furniture", "furniture by kind" ),
	} );
	return table;
}
const limen::property::Table& limen::nav::World::properties() {
	using Self = limen::nav::World;
	static const auto table = limen::property::table<Self>( "nav world", {
		LIMEN_PROPERTY( mesh, "nav.mesh", "nav mesh (base64)" ),
		LIMEN_PROPERTY( file, "nav.file", "nav mesh file" ).file(),
		LIMEN_PROPERTY( build, "nav.build", "nav cell size, metres; 0 = none" ),
		LIMEN_PROPERTY( seeds, "nav.seeds", "nav build seeds" ),
		LIMEN_PROPERTY( places, "nav.places", "nav places" ),
		LIMEN_PROPERTY( houses, "town.houses", "houses" ),
	} );
	return table;
}

namespace {
	// (path only: read from the graph's layers)
	static limen::init::Registration navWorld( []{ limen::property::bind( { &limen::nav::World::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );

	using limen::nav::Area; using limen::nav::Link; using limen::nav::Mesh;

	int64_t cellKey( int32_t x, int32_t z ) { return ( int64_t( x ) << 32 ) ^ int64_t( uint32_t( z ) ); }
	float lengthOf( const pod::Vector3f& a, const pod::Vector3f& b ) { const pod::Vector3f d = a - b; return std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z ); }
	// the cross product of two vectors on the ground (x, z)
	float cross2( const pod::Vector3f& a, const pod::Vector3f& b ) { return a.x * b.z - a.z * b.x; }
	bool same( const pod::Vector3f& a, const pod::Vector3f& b ) { return std::abs( a.x - b.x ) < 1.0e-6f && std::abs( a.z - b.z ) < 1.0e-6f; }

	// ends of the shared edge of two areas, or where they are nearest
	void portalOf( const Area& A, const Area& B, pod::Vector3f& a, pod::Vector3f& b ) {
		const float eps = 0.01f;
		const float lx = std::max( A.x0, B.x0 ), hx = std::min( A.x1, B.x1 ), lz = std::max( A.z0, B.z0 ), hz = std::min( A.z1, B.z1 );
		auto at = [&]( float x, float z ) { return pod::Vector3f{ x, A.height( std::clamp( x, A.x0, A.x1 ), std::clamp( z, A.z0, A.z1 ) ), z }; };
		if ( hx >= lx - eps && hz >= lz - eps ) {
			const float dx = hx - lx, dz = hz - lz;
			if ( dx <= eps && dz > eps ) { const float x = ( lx + hx ) * 0.5f; a = at( x, lz ); b = at( x, hz ); return; } // an edge along z
			if ( dz <= eps && dx > eps ) { const float z = ( lz + hz ) * 0.5f; a = at( lx, z ); b = at( hx, z ); return; } // an edge along x
			if ( dx <= eps && dz <= eps ) { a = b = at( ( lx + hx ) * 0.5f, ( lz + hz ) * 0.5f ); return; } // a corner
			if ( dx >= dz ) { const float z = ( lz + hz ) * 0.5f; a = at( lx, z ); b = at( hx, z ); } else { const float x = ( lx + hx ) * 0.5f; a = at( x, lz ); b = at( x, hz ); }
			return;
		}
		const float px = A.x1 < B.x0 ? A.x1 : ( B.x1 < A.x0 ? A.x0 : ( lx + hx ) * 0.5f ), qx = A.x1 < B.x0 ? B.x0 : ( B.x1 < A.x0 ? B.x1 : px );
		const float pz = A.z1 < B.z0 ? A.z1 : ( B.z1 < A.z0 ? A.z0 : ( lz + hz ) * 0.5f ), qz = A.z1 < B.z0 ? B.z0 : ( B.z1 < A.z0 ? B.z1 : pz );
		a = b = at( ( px + qx ) * 0.5f, ( pz + qz ) * 0.5f );
	}

	// shrink a portal by `radius`, narrower than the body is its middle
	void shrink( pod::Vector3f& a, pod::Vector3f& b, float radius ) {
		const float length = std::sqrt( ( b.x - a.x ) * ( b.x - a.x ) + ( b.z - a.z ) * ( b.z - a.z ) );
		if ( length <= 2.0f * radius + 1.0e-4f ) { a = b = ( a + b ) * 0.5f; return; }
		const float t = radius / length;
		const pod::Vector3f d = b - a;
		a = a + d * t; b = b - d * t;
	}

	struct Portal { pod::Vector3f left, right; int32_t area; };
	void funnel( const pod::Vector3f& from, const pod::Vector3f& to, int32_t toArea, limen::stl::vector<Portal> portals, limen::stl::vector<std::pair<pod::Vector3f, int32_t>>& out ) {
		portals.push_back( { to, to, toArea } );
		pod::Vector3f apex = from, left = from, right = from;
		int32_t leftAt = 0, rightAt = 0, apexAt = 0;
		size_t guard = 0;
		const size_t limit = portals.size() * portals.size() + 64;
		for ( int32_t i = 0; i < (int32_t) portals.size() && ++guard < limit; ++i ) {
			const pod::Vector3f newLeft = portals[i].left, newRight = portals[i].right;
			if ( cross2( right - apex, newRight - apex ) >= 0.0f ) { // the right side comes in, or stays
				if ( same( apex, right ) || cross2( left - apex, newRight - apex ) < 0.0f ) { right = newRight; rightAt = i; }
				else {
					out.emplace_back( left, portals[leftAt].area );
					apex = left; apexAt = leftAt; right = apex; left = apex; rightAt = leftAt = apexAt; i = apexAt;
					continue;
				}
			}
			if ( cross2( left - apex, newLeft - apex ) <= 0.0f ) {
				if ( same( apex, left ) || cross2( right - apex, newLeft - apex ) > 0.0f ) { left = newLeft; leftAt = i; }
				else {
					out.emplace_back( right, portals[rightAt].area );
					apex = right; apexAt = rightAt; right = apex; left = apex; rightAt = leftAt = apexAt; i = apexAt;
					continue;
				}
			}
		}
		if ( out.empty() || !same( out.back().first, to ) ) out.emplace_back( to, toArea );
	}
}

namespace {
	// a polygon's plane (Newell's normal) and how its corners go round (+1 counter-clockwise from above, -1 clockwise)
	void planeOf( const limen::stl::vector<pod::Vector3f>& corners, pod::Vector3f& normal, float& turn ) {
		normal = {};
		for ( size_t i = 0, n = corners.size(); i < n; ++i ) {
			const auto& a = corners[i], & b = corners[( i + 1 ) % n];
			normal.x += ( a.y - b.y ) * ( a.z + b.z ); normal.y += ( a.z - b.z ) * ( a.x + b.x ); normal.z += ( a.x - b.x ) * ( a.y + b.y );
		}
		turn = normal.y >= 0.0f ? 1.0f : -1.0f;
	}
}
float limen::nav::Area::height( float x, float z ) const {
	if ( corners.size() >= 3 ) {
		pod::Vector3f n; float turn;
		::planeOf( corners, n, turn );
		if ( std::abs( n.y ) > 1.0e-6f ) return corners[0].y - ( n.x * ( x - corners[0].x ) + n.z * ( z - corners[0].z ) ) / n.y;
		float sum = 0.0f; for ( const auto& c : corners ) sum += c.y; return sum / corners.size();
	}
	const float u = x1 > x0 ? std::clamp( ( x - x0 ) / ( x1 - x0 ), 0.0f, 1.0f ) : 0.0f, v = z1 > z0 ? std::clamp( ( z - z0 ) / ( z1 - z0 ), 0.0f, 1.0f ) : 0.0f;
	return y[0] * ( 1 - u ) * ( 1 - v ) + y[1] * u * ( 1 - v ) + y[2] * ( 1 - u ) * v + y[3] * u * v;
}
bool limen::nav::Area::contains( float x, float z, float margin ) const {
	if ( !( x >= x0 - margin && x <= x1 + margin && z >= z0 - margin && z <= z1 + margin ) ) return false;
	if ( corners.size() < 3 ) return true;
	// (on the inner side of each edge, or within the margin of it)
	pod::Vector3f n; float turn;
	::planeOf( corners, n, turn );
	for ( size_t i = 0, count = corners.size(); i < count; ++i ) {
		const auto& a = corners[i], & b = corners[( i + 1 ) % count];
		const pod::Vector3f edge = { b.x - a.x, 0.0f, b.z - a.z }, to = { x - a.x, 0.0f, z - a.z };
		const float length = std::sqrt( edge.x * edge.x + edge.z * edge.z );
		if ( length < 1.0e-6f ) continue;
		if ( -turn * cross2( edge, to ) / length < -margin ) return false;
	}
	return true;
}
pod::Vector3f limen::nav::Area::centre() const {
	if ( corners.size() >= 3 ) {
		pod::Vector3f sum = {};
		for ( const auto& c : corners ) sum = sum + c;
		sum = sum / (float) corners.size();
		return { sum.x, height( sum.x, sum.z ), sum.z };
	}
	const float x = ( x0 + x1 ) * 0.5f, z = ( z0 + z1 ) * 0.5f;
	return { x, height( x, z ), z };
}

uint32_t limen::nav::Mesh::add( const Area& area ) {
	areas.emplace_back( area );
	keys[area.key] = (uint32_t) areas.size() - 1;
	finished = false;
	return (uint32_t) areas.size() - 1;
}
void limen::nav::Mesh::link( uint32_t from, uint32_t to, bool both ) {
	if ( from >= areas.size() || to >= areas.size() || from == to ) return;
	auto exists = [&]( uint32_t a, uint32_t b ) { for ( auto& l : areas[a].links ) if ( l.to == b && l.kind == WALK ) return true; return false; };
	Link forward; forward.to = to; portalOf( areas[from], areas[to], forward.a, forward.b );
	if ( !exists( from, to ) ) areas[from].links.emplace_back( forward );
	if ( both && !exists( to, from ) ) { Link back; back.to = from; portalOf( areas[to], areas[from], back.a, back.b ); areas[to].links.emplace_back( back ); }
}
void limen::nav::Mesh::linkAcross( uint32_t from, uint32_t to, const pod::Vector3f& a, const pod::Vector3f& b, bool both ) {
	if ( from >= areas.size() || to >= areas.size() || from == to ) return;
	auto add = [&]( uint32_t at, uint32_t other ) {
		const auto& area = areas[at];
		auto on = [&]( const pod::Vector3f& p ) { return pod::Vector3f{ p.x, area.height( std::clamp( p.x, area.x0, area.x1 ), std::clamp( p.z, area.z0, area.z1 ) ), p.z }; };
		for ( auto& l : areas[at].links ) if ( l.to == other && l.kind == WALK ) return; // once
		Link link; link.to = other; link.a = on( a ); link.b = on( b );
		areas[at].links.emplace_back( link );
	};
	add( from, to );
	if ( both ) add( to, from );
}
void limen::nav::Mesh::ladder( uint32_t from, uint32_t to, const pod::Vector3f& on, const pod::Vector3f& off, bool both ) {
	if ( from >= areas.size() || to >= areas.size() || from == to ) return;
	Link up; up.to = to; up.a = up.b = on; up.exit = off; up.kind = LADDER;
	areas[from].links.emplace_back( up );
	if ( both ) { Link down; down.to = from; down.a = down.b = off; down.exit = on; down.kind = LADDER; areas[to].links.emplace_back( down ); }
}
void limen::nav::Mesh::finish() {
	grid.clear(); keys.clear();
	for ( uint32_t i = 0; i < areas.size(); ++i ) {
		keys[areas[i].key] = i;
		const auto& a = areas[i];
		const int32_t cx0 = (int32_t) std::floor( a.x0 / cell ), cx1 = (int32_t) std::floor( a.x1 / cell ), cz0 = (int32_t) std::floor( a.z0 / cell ), cz1 = (int32_t) std::floor( a.z1 / cell );
		for ( int32_t x = cx0; x <= cx1; ++x ) for ( int32_t z = cz0; z <= cz1; ++z ) grid[cellKey( x, z )].emplace_back( i );
	}
	finished = true;
}
int32_t limen::nav::Mesh::index( uint32_t key ) const {
	auto it = keys.find( key );
	return it == keys.end() ? -1 : (int32_t) it->second;
}
size_t limen::nav::Mesh::links() const {
	size_t n = 0;
	for ( auto& a : areas ) n += a.links.size();
	return n;
}
void limen::nav::Mesh::bounds( pod::Vector3f& lo, pod::Vector3f& hi ) const {
	lo = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
	hi = { -lo.x, -lo.y, -lo.z };
	for ( auto& a : areas ) {
		lo.x = std::min( lo.x, a.x0 ); lo.z = std::min( lo.z, a.z0 ); hi.x = std::max( hi.x, a.x1 ); hi.z = std::max( hi.z, a.z1 );
		for ( float y : a.y ) { lo.y = std::min( lo.y, y ); hi.y = std::max( hi.y, y ); }
	}
}
int32_t limen::nav::Mesh::locate( const pod::Vector3f& at, float above, float below ) const {
	int32_t best = -1; float bestDistance = std::numeric_limits<float>::max();
	auto look = [&]( uint32_t i ) {
		const auto& a = areas[i];
		if ( !a.contains( at.x, at.z, 1.0e-4f ) ) return;
		const float h = a.height( at.x, at.z ), d = h - at.y; // positive: the surface is over the point
		if ( d > above || -d > below ) return;
		const float score = d > 0.0f ? d * 4.0f : -d;
		if ( score < bestDistance ) { bestDistance = score; best = (int32_t) i; }
	};
	if ( !finished ) { for ( uint32_t i = 0; i < areas.size(); ++i ) look( i ); return best; }
	auto it = grid.find( cellKey( (int32_t) std::floor( at.x / cell ), (int32_t) std::floor( at.z / cell ) ) );
	if ( it != grid.end() ) for ( uint32_t i : it->second ) look( i );
	return best;
}
int32_t limen::nav::Mesh::nearest( const pod::Vector3f& at, float distance, pod::Vector3f* where, const std::function<bool( const pod::Vector3f& )>& reaches ) const {
	int32_t best = -1; float bestDistance = distance;
	// (with `reaches`: each within it, nearest first, until one is reached)
	limen::stl::vector<std::pair<float, std::pair<int32_t, pod::Vector3f>>> candidates;
	auto look = [&]( uint32_t i ) {
		const auto& a = areas[i];
		float x = std::clamp( at.x, a.x0, a.x1 ), z = std::clamp( at.z, a.z0, a.z1 );
		// (a polygon's: the point if it is in it, else the nearest of its edges')
		if ( a.corners.size() >= 3 && !a.contains( at.x, at.z ) ) {
			float best = std::numeric_limits<float>::max();
			for ( size_t k = 0, count = a.corners.size(); k < count; ++k ) {
				const auto& p = a.corners[k], & q = a.corners[( k + 1 ) % count];
				const float ex = q.x - p.x, ez = q.z - p.z, ll = ex * ex + ez * ez;
				const float t = ll > 0.0f ? std::clamp( ( ( at.x - p.x ) * ex + ( at.z - p.z ) * ez ) / ll, 0.0f, 1.0f ) : 0.0f;
				const float cx = p.x + ex * t, cz = p.z + ez * t, d = ( cx - at.x ) * ( cx - at.x ) + ( cz - at.z ) * ( cz - at.z );
				if ( d < best ) { best = d; x = cx; z = cz; }
			}
		} else if ( a.corners.size() >= 3 ) { x = at.x; z = at.z; }
		const pod::Vector3f p = { x, a.height( x, z ), z };
		const float d = lengthOf( p, at );
		if ( reaches && d < distance ) candidates.push_back( { d, { (int32_t) i, p } } );
		else if ( !reaches && d < bestDistance ) { bestDistance = d; best = (int32_t) i; if ( where ) *where = p; }
	};
	const auto reached = [&]() -> int32_t {
		if ( !reaches ) return best;
		// (one in several cells of the grid is looked at once)
		std::sort( candidates.begin(), candidates.end(), []( const auto& l, const auto& r ) { return l.first != r.first ? l.first < r.first : l.second.first < r.second.first; } );
		candidates.erase( std::unique( candidates.begin(), candidates.end(), []( const auto& l, const auto& r ) { return l.second.first == r.second.first; } ), candidates.end() );
		for ( const auto& [ d, found ] : candidates ) if ( reaches( found.second ) ) { if ( where ) *where = found.second; return found.first; }
		// (none reached: the nearest, as with none asked)
		if ( candidates.empty() ) return -1;
		if ( where ) *where = candidates.front().second.second;
		return candidates.front().second.first;
	};
	if ( !finished ) { for ( uint32_t i = 0; i < areas.size(); ++i ) look( i ); return reached(); }
	const int32_t cx0 = (int32_t) std::floor( ( at.x - distance ) / cell ), cx1 = (int32_t) std::floor( ( at.x + distance ) / cell ), cz0 = (int32_t) std::floor( ( at.z - distance ) / cell ), cz1 = (int32_t) std::floor( ( at.z + distance ) / cell );
	for ( int32_t x = cx0; x <= cx1; ++x ) for ( int32_t z = cz0; z <= cz1; ++z ) {
		auto it = grid.find( cellKey( x, z ) );
		if ( it != grid.end() ) for ( uint32_t i : it->second ) look( i );
	}
	return reached();
}

limen::nav::Path limen::nav::find( const Mesh& mesh, const pod::Vector3f& fromIn, const pod::Vector3f& toIn, const Query& query ) {
	Path path;
	pod::Vector3f from = fromIn, to = toIn;
	auto place = [&]( pod::Vector3f& at ) -> int32_t {
		int32_t area = mesh.locate( at, query.above, query.below );
		if ( area < 0 ) {
			pod::Vector3f where;
			const pod::Vector3f off = at;
			const auto reaches = [&]( const pod::Vector3f& on ) { return query.reaches( off, on ); };
			area = query.reaches ? mesh.nearest( at, query.snap, &where, reaches ) : mesh.nearest( at, query.snap, &where );
			// (none so near, a node graph's nodes far apart and it between two: one it reaches within four times as far, Source's NearestNodeToPoint)
			if ( area < 0 && query.reaches ) { area = mesh.nearest( at, query.snap * 4.0f, &where, reaches ); if ( 0 <= area && !reaches( where ) ) area = -1; }
			if ( 0 <= area ) at = where;
		}
		return area;
	};
	const int32_t start = place( from ), goal = place( to );
	path.from = start; path.to = goal;
	if ( start < 0 || goal < 0 ) return path;
	auto stepOf = [&]( const pod::Vector3f& at, int32_t area, uint8_t kind ) {
		Step step; step.kind = kind; step.area = area; step.at = at;
		if ( 0 <= area ) { const auto& a = mesh.areas[area]; step.at.y = a.height( std::clamp( at.x, a.x0, a.x1 ), std::clamp( at.z, a.z0, a.z1 ) ); }
		return step;
	};
	if ( start == goal ) {
		path.steps = { stepOf( from, start, WALK ), stepOf( to, goal, WALK ) };
		path.complete = true; path.length = lengthOf( path.steps[0].at, path.steps[1].at );
		return path;
	}

	// the search: from the portal that an area was got into by (its middle) to the next
	struct Node { float g = std::numeric_limits<float>::max(); pod::Vector3f entry = {}; int32_t parent = -1, via = -1; bool closed = false; };
	limen::stl::vector<Node> nodes( mesh.areas.size() );
	typedef std::pair<float, int32_t> Open;
	std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
	nodes[start].g = 0.0f; nodes[start].entry = from;
	open.push( { lengthOf( from, to ), start } );
	int32_t nearestArea = start; float nearestDistance = lengthOf( from, to );
	bool reached = false;
	while ( !open.empty() ) {
		const int32_t u = open.top().second; open.pop();
		if ( nodes[u].closed ) continue;
		nodes[u].closed = true;
		++path.expanded;
		const float toGoal = lengthOf( nodes[u].entry, to );
		if ( toGoal < nearestDistance ) { nearestDistance = toGoal; nearestArea = u; }
		if ( u == goal ) { reached = true; break; }
		if ( path.expanded >= query.expand ) break;
		const auto& area = mesh.areas[u];
		for ( size_t i = 0; i < area.links.size(); ++i ) {
			const auto& link = area.links[i];
			if ( nodes[link.to].closed || ( query.skips && query.skips( (uint32_t) u, link.to ) ) ) continue;
			const pod::Vector3f at = ( link.a + link.b ) * 0.5f;
			const pod::Vector3f entry = link.kind == LADDER ? link.exit : at;
			const float g = nodes[u].g + lengthOf( nodes[u].entry, at ) + ( link.kind == LADDER ? lengthOf( at, link.exit ) : 0.0f );
			if ( g >= nodes[link.to].g ) continue;
			nodes[link.to].g = g; nodes[link.to].entry = entry; nodes[link.to].parent = u; nodes[link.to].via = (int32_t) i;
			open.push( { g + lengthOf( entry, to ), link.to } );
		}
	}
	path.complete = reached;
	const int32_t last = reached ? goal : nearestArea;
	if ( last == start ) { path.steps = { stepOf( from, start, WALK ) }; return path; }
	if ( !reached ) to = nodes[last].entry;

	// the chain of areas, and the link that was taken into each
	limen::stl::vector<int32_t> chain;
	for ( int32_t at = last; 0 <= at; at = nodes[at].parent ) chain.push_back( at );
	std::reverse( chain.begin(), chain.end() );

	// straighten the way between ladders, a ladder is a point to go to and one to come out at
	path.steps.push_back( stepOf( from, start, WALK ) );
	pod::Vector3f cursor = from; int32_t cursorArea = start;
	limen::stl::vector<Portal> portals;
	auto flush = [&]( const pod::Vector3f& end, int32_t endArea ) {
		limen::stl::vector<std::pair<pod::Vector3f, int32_t>> points;
		funnel( cursor, end, endArea, portals, points );
		for ( auto& [point, area] : points ) path.steps.push_back( stepOf( point, area, WALK ) );
		portals.clear();
	};
	for ( size_t i = 1; i < chain.size(); ++i ) {
		const auto& link = mesh.areas[chain[i - 1]].links[nodes[chain[i]].via];
		if ( link.kind == LADDER ) {
			flush( link.a, chain[i - 1] );
			path.steps.push_back( stepOf( link.exit, chain[i], LADDER ) );
			cursor = link.exit; cursorArea = chain[i];
			continue;
		}
		pod::Vector3f a = link.a, b = link.b;
		shrink( a, b, query.radius );
		// which end is on the left walking through
		const pod::Vector3f mid = ( link.a + link.b ) * 0.5f, towards = mesh.areas[chain[i]].centre() - mid;
		if ( cross2( b - a, towards ) < 0.0f ) std::swap( a, b );
		portals.push_back( { a, b, chain[i - 1] } );
	}
	(void) cursorArea;
	flush( to, last );
	for ( size_t i = 1; i < path.steps.size(); ++i ) if ( path.steps[i].kind == WALK ) path.length += lengthOf( path.steps[i - 1].at, path.steps[i].at ); else path.length += lengthOf( path.steps[i - 1].at, path.steps[i].at );
	return path;
}

// ---- a mesh built for a world that has none ----

limen::nav::Builder::Builder( float x0, float z0, float x1, float z1, const Settings& settings ) : m_settings( settings ), m_x0( x0 ), m_z0( z0 ) {
	m_width = std::max<int32_t>( 1, (int32_t) std::ceil( ( x1 - x0 ) / settings.cell ) );
	m_depth = std::max<int32_t>( 1, (int32_t) std::ceil( ( z1 - z0 ) / settings.cell ) );
	m_first.reserve( size_t( m_width ) * m_depth + 1 );
}
float limen::nav::Builder::progress() const {
	if ( m_phase == 0 ) return 0.5f * m_row / m_depth;
	if ( m_phase == 1 ) return 0.5f + 0.5f * m_row / m_depth;
	return 1.0f;
}
bool limen::nav::Builder::advance( const Floors& floors, const Blocked& blocked, double budgetMs ) {
	const auto started = std::chrono::steady_clock::now();
	const float cell = m_settings.cell;
	auto over = [&]() { return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count() >= budgetMs; };
	limen::stl::vector<float> found;
	while ( m_phase == 0 && m_row < m_depth ) {
		const float z = m_z0 + ( m_row + 0.5f ) * cell;
		for ( int32_t ix = 0; ix < m_width; ++ix ) {
			m_first.push_back( (uint32_t) m_nodes.size() );
			found.clear();
			floors( m_x0 + ( ix + 0.5f ) * cell, z, found );
			std::sort( found.begin(), found.end() );
			for ( float y : found ) { Node node; node.y = y; m_nodes.push_back( node ); }
		}
		if ( ++m_row >= m_depth ) { m_first.push_back( (uint32_t) m_nodes.size() ); m_phase = 1; m_row = 0; }
		if ( over() ) return false;
	}
	// links to the east and north cell's floor within a step if nothing is between
	while ( m_phase == 1 && m_row < m_depth ) {
		const float z = m_z0 + ( m_row + 0.5f ) * cell;
		for ( int32_t ix = 0; ix < m_width; ++ix ) {
			const size_t column = size_t( m_row ) * m_width + ix;
			for ( uint32_t n = m_first[column]; n < m_first[column + 1]; ++n ) {
				const pod::Vector3f here = { m_x0 + ( ix + 0.5f ) * cell, m_nodes[n].y, z };
				auto reach = [&]( size_t other, float ox, float oz ) -> int32_t {
					int32_t best = -1; float bestDistance = m_settings.step + 1.0e-4f;
					for ( uint32_t m = m_first[other]; m < m_first[other + 1]; ++m ) { const float d = std::abs( m_nodes[m].y - m_nodes[n].y ); if ( d <= bestDistance ) { bestDistance = d; best = (int32_t) m; } }
					if ( best >= 0 && blocked && blocked( here, { ox, m_nodes[best].y, oz } ) ) return -1;
					return best;
				};
				if ( ix + 1 < m_width ) m_nodes[n].east = reach( column + 1, here.x + cell, z );
				if ( m_row + 1 < m_depth ) m_nodes[n].north = reach( column + m_width, here.x, z + cell );
			}
		}
		if ( ++m_row >= m_depth ) { m_phase = 2; m_row = 0; }
		if ( over() ) return false;
	}
	return m_phase == 2;
}
void limen::nav::Builder::finish( Mesh& out, const limen::stl::vector<pod::Vector3f>& seeds, const Regions& regions ) const {
	out = Mesh();
	if ( m_phase < 2 ) return;
	const size_t count = m_nodes.size();
	const float cell = m_settings.cell;
	auto columnOf = [&]( uint32_t node ) { return size_t( std::upper_bound( m_first.begin(), m_first.end(), node ) - m_first.begin() ) - 1; };
	// what the seeds can walk to (the links go one way in the arrays: the graph is walked both ways)
	limen::stl::vector<uint8_t> keep( count, seeds.empty() ? 1 : 0 );
	if ( !seeds.empty() ) {
		limen::stl::vector<limen::stl::vector<uint32_t>> back( count );
		for ( uint32_t n = 0; n < count; ++n ) { if ( 0 <= m_nodes[n].east ) back[m_nodes[n].east].push_back( n ); if ( 0 <= m_nodes[n].north ) back[m_nodes[n].north].push_back( n ); }
		limen::stl::vector<uint32_t> stack;
		for ( auto& seed : seeds ) {
			const int32_t ix = (int32_t) std::floor( ( seed.x - m_x0 ) / cell ), iz = (int32_t) std::floor( ( seed.z - m_z0 ) / cell );
			if ( ix < 0 || iz < 0 || ix >= m_width || iz >= m_depth ) continue;
			const size_t column = size_t( iz ) * m_width + ix;
			int32_t best = -1; float bestDistance = 1.0f;
			for ( uint32_t n = m_first[column]; n < m_first[column + 1]; ++n ) { const float d = std::abs( m_nodes[n].y - seed.y ); if ( d < bestDistance ) { bestDistance = d; best = (int32_t) n; } }
			if ( best >= 0 && !keep[best] ) { keep[best] = 1; stack.push_back( (uint32_t) best ); }
		}
		if ( stack.empty() ) std::fill( keep.begin(), keep.end(), 1 );
		while ( !stack.empty() ) {
			const uint32_t n = stack.back(); stack.pop_back();
			for ( int32_t m : { m_nodes[n].east, m_nodes[n].north } ) if ( 0 <= m && !keep[m] ) { keep[m] = 1; stack.push_back( (uint32_t) m ); }
			for ( uint32_t m : back[n] ) if ( !keep[m] ) { keep[m] = 1; stack.push_back( m ); }
		}
	}
	limen::stl::vector<int32_t> place( count, -1 );
	if ( regions ) for ( uint32_t n = 0; n < count; ++n ) { if ( !keep[n] ) continue; const size_t column = columnOf( n ); place[n] = regions( m_x0 + ( column % m_width + 0.5f ) * cell, m_z0 + ( column / m_width + 0.5f ) * cell ); }
	// rectangles: from the first free cell east while linked and flat, then north while every cell of the row is, linked to the one before and the row below
	limen::stl::vector<int32_t> area( count, -1 );
	for ( uint32_t n = 0; n < count; ++n ) {
		if ( !keep[n] || 0 <= area[n] ) continue;
		const size_t column = columnOf( n );
		const int32_t ix = (int32_t) ( column % m_width ), iz = (int32_t) ( column / m_width );
		const float reference = m_nodes[n].y;
		auto fits = [&]( int32_t m ) { return 0 <= m && keep[m] && area[m] < 0 && place[m] == place[n] && std::abs( m_nodes[m].y - reference ) <= m_settings.flat; };
		limen::stl::vector<uint32_t> row = { n };
		while ( fits( m_nodes[row.back()].east ) ) row.push_back( (uint32_t) m_nodes[row.back()].east );
		limen::stl::vector<limen::stl::vector<uint32_t>> rows = { row };
		for ( ;; ) {
			limen::stl::vector<uint32_t> next;
			bool whole = true;
			for ( size_t i = 0; i < rows.back().size() && whole; ++i ) {
				const int32_t up = m_nodes[rows.back()[i]].north;
				if ( !fits( up ) || ( i > 0 && m_nodes[next.back()].east != up ) ) whole = false; else next.push_back( (uint32_t) up );
			}
			if ( !whole ) break;
			rows.push_back( next );
		}
		float sum = 0; size_t cells = 0;
		for ( auto& r : rows ) for ( uint32_t m : r ) { area[m] = (int32_t) out.areas.size(); sum += m_nodes[m].y; ++cells; }
		Area merged;
		merged.key = (uint32_t) out.areas.size() + 1;
		merged.place = place[n];
		merged.x0 = m_x0 + ix * cell; merged.x1 = merged.x0 + row.size() * cell;
		merged.z0 = m_z0 + iz * cell; merged.z1 = merged.z0 + rows.size() * cell;
		for ( float& y : merged.y ) y = sum / cells;
		out.add( merged );
	}
	// links across crossed cell edges that are not a wall
	struct Edge { float x0, z0, x1, z1; };
	limen::stl::unordered_map<uint64_t, Edge> edges;
	for ( uint32_t n = 0; n < count; ++n ) {
		if ( area[n] < 0 ) continue;
		const size_t column = columnOf( n );
		const float x = m_x0 + ( column % m_width ) * cell, z = m_z0 + ( column / m_width ) * cell;
		auto cross = [&]( int32_t m, float ex0, float ez0, float ex1, float ez1 ) {
			if ( m < 0 || area[m] < 0 || area[m] == area[n] ) return;
			const uint64_t key = ( uint64_t( std::min( area[n], area[m] ) ) << 32 ) | uint64_t( std::max( area[n], area[m] ) );
			auto it = edges.find( key );
			if ( it == edges.end() ) edges[key] = { ex0, ez0, ex1, ez1 };
			else { it->second.x0 = std::min( it->second.x0, ex0 ); it->second.z0 = std::min( it->second.z0, ez0 ); it->second.x1 = std::max( it->second.x1, ex1 ); it->second.z1 = std::max( it->second.z1, ez1 ); }
		};
		cross( m_nodes[n].east, x + cell, z, x + cell, z + cell ); // the edge to the east: along z
		cross( m_nodes[n].north, x, z + cell, x + cell, z + cell ); // and to the north: along x
	}
	for ( auto& [key, edge] : edges ) out.linkAcross( (uint32_t) ( key >> 32 ), (uint32_t) ( key & 0xFFFFFFFFu ), { edge.x0, 0, edge.z0 }, { edge.x1, 0, edge.z1 } );
	out.finish();
}

namespace {
	constexpr uint32_t PACK_MAGIC = 0x564E4655; // "UFNV"
	constexpr uint32_t PACK_VERSION = 2; // (2: an area's polygon; 1 read too)
}

limen::stl::vector<uint8_t> limen::nav::pack( const Mesh& mesh ) {
	limen::stl::vector<uint8_t> bytes;
	limen::stl::writer out( bytes );
	out.u32( PACK_MAGIC ); out.u32( PACK_VERSION );
	out.u32( (uint32_t) mesh.places.size() );
	for ( auto& place : mesh.places ) { out.u16( (uint16_t) place.size() ); out.bytes( place.data(), place.size() ); }
	out.u32( (uint32_t) mesh.areas.size() );
	for ( auto& area : mesh.areas ) {
		out.u32( area.key );
		out.f32( area.x0 ); out.f32( area.z0 ); out.f32( area.x1 ); out.f32( area.z1 );
		for ( float y : area.y ) out.f32( y );
		out.u32( (uint32_t) area.place ); out.u32( area.flags );
		out.u32( (uint32_t) area.links.size() );
		for ( auto& link : area.links ) { out.u32( link.to ); for ( const auto* v : { &link.a, &link.b, &link.exit } ) { out.f32( v->x ); out.f32( v->y ); out.f32( v->z ); } out.u8( link.kind ); }
		out.u32( (uint32_t) area.corners.size() );
		for ( const auto& c : area.corners ) { out.f32( c.x ); out.f32( c.y ); out.f32( c.z ); }
	}
	return bytes;
}

bool limen::nav::unpack( const uint8_t* data, size_t size, Mesh& out, limen::stl::string& error ) {
	out = Mesh();
	limen::stl::reader in( data, size );
	auto fail = [&]( const char* why ) { out = Mesh(); error = why; return false; };
	if ( in.u32() != PACK_MAGIC ) return fail( "not a packed navigation mesh" );
	const uint32_t version = in.u32();
	if ( version != PACK_VERSION && version != 1 ) return fail( "a version of packed navigation mesh that is not read" );
	const uint32_t places = in.u32();
	if ( places > size ) return fail( "a packed navigation mesh that is cut short" );
	for ( uint32_t i = 0; i < places && in.ok(); ++i ) {
		limen::stl::string place( in.u16(), '\0' );
		if ( !in.bytes( place.data(), place.size() ) ) return fail( "a packed navigation mesh that is cut short" );
		out.places.emplace_back( std::move( place ) );
	}
	const uint32_t areas = in.u32();
	if ( areas > size ) return fail( "a packed navigation mesh that is cut short" );
	const auto vec = [&]{ pod::Vector3f v; v.x = in.f32(); v.y = in.f32(); v.z = in.f32(); return v; };
	for ( uint32_t i = 0; i < areas && in.ok(); ++i ) {
		Area area;
		area.key = in.u32();
		area.x0 = in.f32(); area.z0 = in.f32(); area.x1 = in.f32(); area.z1 = in.f32();
		for ( float& y : area.y ) y = in.f32();
		area.place = (int32_t) in.u32(); area.flags = in.u32();
		const uint32_t links = in.u32();
		if ( !in.ok() || links > size ) return fail( "a packed navigation mesh that is cut short" );
		area.links.resize( links );
		for ( auto& link : area.links ) { link.to = in.u32(); link.a = vec(); link.b = vec(); link.exit = vec(); link.kind = in.u8(); }
		if ( version >= 2 ) {
			const uint32_t corners = in.u32();
			if ( !in.ok() || corners > size ) return fail( "a packed navigation mesh that is cut short" );
			area.corners.resize( corners );
			for ( auto& c : area.corners ) c = vec();
		}
		if ( area.place >= (int32_t) out.places.size() ) return fail( "a packed navigation mesh with an area in a place that it does not have" );
		out.areas.emplace_back( std::move( area ) );
	}
	if ( !in.ok() ) return fail( "a packed navigation mesh that is cut short" );
	for ( auto& area : out.areas ) for ( auto& link : area.links ) if ( link.to >= out.areas.size() ) return fail( "a packed navigation mesh with a link to an area that it does not have" );
	out.finish();
	return true;
}

namespace {
	// readers of other formats, by lowercased extension
	limen::stl::unordered_map<limen::stl::string, limen::nav::Reader>& readers() { static limen::stl::unordered_map<limen::stl::string, limen::nav::Reader> map; return map; }
}
void limen::nav::registerReader( const limen::stl::string& extension, Reader reader ) { ::readers()[limen::string::lowercase( extension )] = reader; }
bool limen::nav::unregisterReader( const limen::stl::string& extension ) { return ::readers().erase( limen::string::lowercase( extension ) ) > 0; }
bool limen::nav::read( const limen::stl::string& filename, Mesh& out, limen::stl::string& error ) {
	const auto found = ::readers().find( limen::string::lowercase( limen::io::extension( filename ) ) );
	if ( found == ::readers().end() ) { error = "no reader for the file's format"; return false; }
	limen::stl::vector<uint8_t> bytes;
	if ( !limen::io::readAsBuffer( bytes, filename ) ) { error = "the file cannot be read"; return false; }
	return found->second( bytes, out, error );
}
