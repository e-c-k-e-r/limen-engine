// a world's regions, the policies that score them and the streamer, see limen/engine/region/region.h
#include <limen/engine/region/region.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace {
	constexpr float INFINITE = std::numeric_limits<float>::max();
	constexpr int64_t KEY_BIAS = 1048576;
	// the boxes of a BSP are whole units and a viewer isn't: a viewpoint at the edge of a cluster's union box is in it
	constexpr float HELD = 0.25f;

	// the nearest of the viewpoints to a region by `measure`
	template<typename Measure>
	void scoreAll( const limen::region::Map& map, const limen::stl::vector<limen::region::Viewpoint>& viewpoints, float limit, limen::stl::vector<limen::region::Score>& out, Measure&& measure ) {
		out.clear();
		if ( viewpoints.empty() ) return;
		for ( limen::region::Id id = 0; id < map.size(); ++id ) {
			float best = INFINITE;
			for ( auto& viewpoint : viewpoints ) best = std::min( best, measure( map.at( id ), viewpoint ) );
			if ( best <= limit ) out.push_back( { id, best } );
		}
	}
}

bool limen::region::Bounds::contains( const pod::Vector3f& p ) const {
	return valid && lo.x <= p.x && p.x <= hi.x && lo.y <= p.y && p.y <= hi.y && lo.z <= p.z && p.z <= hi.z;
}
float limen::region::Bounds::distance( const pod::Vector3f& p ) const {
	const float x = std::max( std::max( lo.x - p.x, p.x - hi.x ), 0.0f );
	const float y = std::max( std::max( lo.y - p.y, p.y - hi.y ), 0.0f );
	const float z = std::max( std::max( lo.z - p.z, p.z - hi.z ), 0.0f );
	return std::sqrt( x * x + y * y + z * z );
}
bool limen::region::Bounds::overlaps( const Bounds& other ) const {
	return valid && other.valid && lo.x <= other.hi.x && other.lo.x <= hi.x && lo.y <= other.hi.y && other.lo.y <= hi.y && lo.z <= other.hi.z && other.lo.z <= hi.z;
}

float limen::region::Bounds::volume() const {
	return valid ? std::max( hi.x - lo.x, 0.0f ) * std::max( hi.y - lo.y, 0.0f ) * std::max( hi.z - lo.z, 0.0f ) : 0.0f;
}

limen::region::Id limen::region::Map::add( const Region& region ) {
	const Id id = (Id) regions.size();
	regions.emplace_back( region );
	links.emplace_back();
	points.emplace_back();
	widths.emplace_back();
	sees.emplace_back();
	return id;
}
limen::region::Id limen::region::Map::ensure( uint64_t key, const Region& region ) {
	auto found = keys.find( key );
	if ( found != keys.end() ) return found->second;
	const Id id = add( region );
	regions[id].key = key;
	keys.emplace( key, id );
	return id;
}
limen::region::Id limen::region::Map::find( uint64_t key ) const {
	auto found = keys.find( key );
	return found == keys.end() ? NONE : found->second;
}
void limen::region::Map::link( Id a, Id b ) {
	if ( a == b || !has( a ) || !has( b ) ) return;
	const pod::Vector3f ca = regions[a].center(), cb = regions[b].center();
	link( a, b, { ( ca.x + cb.x ) * 0.5f, ( ca.y + cb.y ) * 0.5f, ( ca.z + cb.z ) * 0.5f } );
}
void limen::region::Map::link( Id a, Id b, const pod::Vector3f& at, float radius ) {
	if ( a == b || !has( a ) || !has( b ) ) return;
	auto join = [&]( Id from, Id to ) {
		auto& list = links[from];
		if ( std::find( list.begin(), list.end(), to ) != list.end() ) return;
		list.push_back( to );
		points[from].push_back( at );
		widths[from].push_back( radius );
	};
	join( a, b ); join( b, a );
}
const limen::stl::vector<limen::region::Id>& limen::region::Map::neighbours( Id id ) const {
	static const limen::stl::vector<Id> none;
	return has( id ) ? links[id] : none;
}
const limen::stl::vector<pod::Vector3f>& limen::region::Map::portals( Id id ) const {
	static const limen::stl::vector<pod::Vector3f> none;
	return has( id ) ? points[id] : none;
}
const limen::stl::vector<float>& limen::region::Map::radii( Id id ) const {
	static const limen::stl::vector<float> none;
	return has( id ) ? widths[id] : none;
}
limen::region::Id limen::region::Map::locate( const pod::Vector3f& point, float slack ) const {
	Id best = NONE;
	float volume = INFINITE;
	for ( Id id = 0; id < regions.size(); ++id ) {
		if ( !regions[id].bounds.contains( point ) ) continue;
		const float v = regions[id].bounds.volume();
		if ( v < volume ) { volume = v; best = id; }
	}
	if ( best != NONE || slack <= 0.0f ) return best;
	float nearest = slack;
	for ( Id id = 0; id < regions.size(); ++id ) {
		if ( !regions[id].bounds.valid ) continue;
		const float d = regions[id].bounds.distance( point );
		if ( d <= nearest ) { nearest = d; best = id; }
	}
	return best;
}
void limen::region::Map::clear() {
	regions.clear(); links.clear(); points.clear(); widths.clear(); sees.clear(); keys.clear();
}
void limen::region::Map::see( Id from, Id to ) {
	if ( !has( from ) || !has( to ) ) return;
	auto& list = sees[from];
	if ( std::find( list.begin(), list.end(), to ) == list.end() ) list.push_back( to );
}
const limen::stl::vector<limen::region::Id>& limen::region::Map::visible( Id id ) const {
	static const limen::stl::vector<Id> none;
	return has( id ) ? sees[id] : none;
}

void limen::region::Map::overlapping( const Bounds& box, limen::stl::vector<Id>& out ) const {
	out.clear();
	for ( Id id = 0; id < regions.size(); ++id ) if ( regions[id].bounds.overlaps( box ) ) out.push_back( id );
}

void limen::region::scoreByOverlap( size_t regions, const limen::stl::vector<limen::stl::vector<Id>>& overlapped, const limen::stl::vector<Score>& scores, limen::stl::vector<Score>& out ) {
	out.clear();
	limen::stl::vector<float> byRegion( regions, std::numeric_limits<float>::max() );
	for ( auto& score : scores ) if ( score.id < regions ) byRegion[score.id] = std::min( byRegion[score.id], score.value );
	for ( size_t box = 0; box < overlapped.size(); ++box ) {
		float least = std::numeric_limits<float>::max();
		for ( Id id : overlapped[box] ) if ( id < regions ) least = std::min( least, byRegion[id] );
		if ( least < std::numeric_limits<float>::max() ) out.push_back( Score{ (Id) box, least } );
	}
}

void limen::region::scoreByPvs( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out, float slack ) {
	out.clear();
	limen::stl::vector<float> best( map.size(), std::numeric_limits<float>::max() );
	for ( auto& viewpoint : viewpoints ) {
		limen::stl::vector<Id> own;
		for ( Id id = 0; id < map.size(); ++id ) if ( map.at( id ).bounds.valid && map.at( id ).bounds.distance( viewpoint.position ) <= HELD ) own.push_back( id );
		if ( own.empty() ) {
			const Id nearest = viewpoint.region != NONE ? viewpoint.region : map.locate( viewpoint.position, slack );
			if ( nearest != NONE ) own.push_back( nearest );
		} else if ( viewpoint.region != NONE && std::find( own.begin(), own.end(), viewpoint.region ) == own.end() ) own.push_back( viewpoint.region );
		for ( Id from : own ) {
			best[from] = 0.0f;
			for ( Id to : map.visible( from ) ) {
				const float away = map.at( to ).bounds.valid ? map.at( to ).bounds.distance( viewpoint.position ) : limen::vector::norm( map.at( to ).center() - viewpoint.position );
				if ( away <= limit ) best[to] = std::min( best[to], away );
			}
		}
	}
	for ( Id id = 0; id < map.size(); ++id ) if ( best[id] < std::numeric_limits<float>::max() ) out.push_back( Score{ id, best[id] } );
}

bool limen::region::seenFrom( const Map& map, const pod::Vector3f* points, size_t count, limen::stl::vector<uint32_t>& bits ) {
	bits.assign( ( map.size() + 31 ) / 32, 0u );
	bool held = false, sees = false;
	const auto holds = []( const Region& region, const pod::Vector3f& point ) {
		if ( !region.bounds.valid || region.bounds.distance( point ) > HELD ) return false;
		if ( region.parts.empty() ) return true;
		for ( const auto& part : region.parts ) if ( part.distance( point ) <= HELD ) return true;
		return false;
	};
	for ( size_t p = 0; p < count; ++p ) for ( Id id = 0; id < map.size(); ++id ) {
		if ( !holds( map.at( id ), points[p] ) ) continue;
		held = true;
		bits[id >> 5] |= 1u << ( id & 31 );
		for ( Id to : map.visible( id ) ) { bits[to >> 5] |= 1u << ( to & 31 ); sees = true; }
	}
	return held && sees;
}

void limen::region::scoreByDistance( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out ) {
	scoreAll( map, viewpoints, limit, out, []( const Region& region, const Viewpoint& viewpoint ) {
		return region.bounds.valid ? region.bounds.distance( viewpoint.position ) : limen::vector::distance( region.anchor, viewpoint.position );
	});
}

int limen::region::levelByDistance( float distance, float load, float whole, int previous ) {
	if ( distance <= whole ) return 0;
	const float ratio = load > 0.0f ? distance / load : 1.0f;
	const int level = ratio > 0.775f ? 3 : ratio > 0.548f ? 2 : ratio > 0.316f ? 1 : 0;
	if ( previous < 0 || previous > 3 || previous == level || load <= 0.0f ) return level;
	static const float edges[3] = { 0.316f, 0.548f, 0.775f };
	const float lowest = previous > 0 ? edges[previous - 1] - 0.04f : -1.0f, highest = previous < 3 ? edges[previous] + 0.04f : 1.0e9f;
	return ratio > lowest && ratio <= highest ? previous : level;
}

void limen::region::scoreByHops( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, uint32_t hops, limen::stl::vector<Score>& out, float slack ) {
	out.clear();
	limen::stl::vector<uint32_t> reached( map.size(), std::numeric_limits<uint32_t>::max() );
	limen::stl::vector<Id> frontier, next;
	for ( auto& viewpoint : viewpoints ) {
		const Id id = map.has( viewpoint.region ) ? viewpoint.region : map.locate( viewpoint.position, slack );
		if ( !map.has( id ) || reached[id] == 0 ) continue;
		reached[id] = 0;
		frontier.push_back( id );
		out.push_back( { id, 0.0f } );
	}
	for ( uint32_t depth = 1; depth <= hops && !frontier.empty(); ++depth ) {
		next.clear();
		for ( Id id : frontier ) for ( Id neighbour : map.neighbours( id ) ) {
			if ( reached[neighbour] <= depth ) continue;
			reached[neighbour] = depth;
			next.push_back( neighbour );
			out.push_back( { neighbour, (float) depth } );
		}
		frontier.swap( next );
	}
}

void limen::region::scoreByPath( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float limit, limen::stl::vector<Score>& out, float slack ) {
	out.clear();
	// dijkstra from every viewpoint's region at once: a region's state is its cost and the portal it was entered by, where the way on starts
	struct Item {
		float cost; Id id;
		bool operator>( const Item& other ) const { return cost > other.cost || ( cost == other.cost && id > other.id ); }
	};
	std::priority_queue<Item, limen::stl::vector<Item>, std::greater<Item>> queue;
	limen::stl::vector<float> cost( map.size(), INFINITE );
	limen::stl::vector<pod::Vector3f> arrival( map.size() );
	for ( auto& viewpoint : viewpoints ) {
		const Id id = map.has( viewpoint.region ) ? viewpoint.region : map.locate( viewpoint.position, slack );
		if ( !map.has( id ) ) continue;
		const float start = map.at( id ).bounds.valid ? map.at( id ).bounds.distance( viewpoint.position ) : 0.0f;
		if ( start >= cost[id] ) continue;
		cost[id] = start; arrival[id] = viewpoint.position;
		queue.push( { start, id } );
	}
	while ( !queue.empty() ) {
		const Item item = queue.top(); queue.pop();
		if ( item.cost > cost[item.id] || item.cost > limit ) continue;
		out.push_back( { item.id, item.cost } );
		const auto& next = map.neighbours( item.id );
		const auto& at = map.portals( item.id );
		for ( size_t i = 0; i < next.size(); ++i ) {
			const float through = item.cost + limen::vector::distance( arrival[item.id], at[i] );
			if ( through >= cost[next[i]] || through > limit ) continue;
			cost[next[i]] = through; arrival[next[i]] = at[i];
			queue.push( { through, next[i] } );
		}
	}
}

namespace {
	// cone of sight lines about `axis`, `half` radians each side; above pi is all round
	struct Cone {
		pod::Vector3f axis = { 0, 0, 1 };
		float half = 4.0f;
		bool round() const { return half >= 3.14159265f; }
	};
	float angleBetween( const pod::Vector3f& a, const pod::Vector3f& b ) {
		return std::acos( std::clamp( limen::vector::dot( a, b ), -1.0f, 1.0f ) );
	}
	// whether `inner` is all in `outer`
	bool contains( const Cone& outer, const Cone& inner ) {
		if ( outer.round() ) return true;
		if ( inner.round() ) return false;
		return angleBetween( outer.axis, inner.axis ) + inner.half <= outer.half + 1.0e-4f;
	}
	// the smallest cone that has both
	Cone bounding( const Cone& a, const Cone& b ) {
		if ( contains( a, b ) ) return a;
		if ( contains( b, a ) ) return b;
		const float theta = angleBetween( a.axis, b.axis );
		Cone out;
		out.half = ( theta + a.half + b.half ) * 0.5f;
		if ( out.half >= 3.14159265f ) { out.half = 4.0f; return out; }
		// from a's axis towards b's, where the cone that has both is centred
		const float s = ( out.half - a.half ) / theta, sine = std::sin( theta );
		out.axis = limen::vector::normalize( a.axis * ( std::sin( ( 1.0f - s ) * theta ) / sine ) + b.axis * ( std::sin( s * theta ) / sine ) );
		return out;
	}
	// two cones' overlap approximated as a cone, the overlap of two caps is not a cap; false if none
	bool common( const Cone& a, const Cone& b, Cone& out ) {
		if ( a.round() ) { out = b; return true; }
		if ( b.round() ) { out = a; return true; }
		const float theta = angleBetween( a.axis, b.axis );
		if ( theta >= a.half + b.half ) return false;
		if ( theta + b.half <= a.half ) { out = b; return true; }
		if ( theta + a.half <= b.half ) { out = a; return true; }
		const float low = theta - b.half, high = a.half;
		const float at = ( low + high ) * 0.5f;
		const float s = at / theta;
		const float sine = std::sin( theta );
		out.axis = limen::vector::normalize( a.axis * ( std::sin( ( 1.0f - s ) * theta ) / sine ) + b.axis * ( std::sin( s * theta ) / sine ) );
		out.half = ( high - low ) * 0.5f;
		return true;
	}
}

void limen::region::scoreByView( const Map& map, const limen::stl::vector<Viewpoint>& viewpoints, float range, limen::stl::vector<Score>& out, float slack ) {
	out.clear();
	limen::stl::vector<float> best( map.size(), INFINITE );
	for ( auto& viewpoint : viewpoints ) {
		const Id start = map.has( viewpoint.region ) ? viewpoint.region : map.locate( viewpoint.position, slack );
		if ( !map.has( start ) ) continue;
		const pod::Vector3f eye = viewpoint.position;
		struct Step { Id region; Cone cone; float cost; };
		limen::stl::vector<Step> stack;
		limen::stl::vector<limen::stl::vector<Cone>> seen( map.size() );
		Cone everywhere;
		constexpr size_t MAX_VIEWS = 6, MAX_STEPS = 200000;
		size_t steps = 0;
		stack.push_back( { start, everywhere, 0.0f } );
		seen[start].push_back( everywhere );
		while ( !stack.empty() ) {
			const Step step = stack.back(); stack.pop_back();
			best[step.region] = std::min( best[step.region], step.cost );
			const auto& next = map.neighbours( step.region );
			const auto& at = map.portals( step.region );
			const auto& width = map.radii( step.region );
			for ( size_t i = 0; i < next.size(); ++i ) {
				const float radius = width[i] > 0.0f ? width[i] : 1.0f;
				const pod::Vector3f line = at[i] - eye;
				const float distance = limen::vector::norm( line );
				if ( distance - radius > range ) continue;
				Cone portal;
				if ( distance > radius ) { portal.axis = line / distance; portal.half = std::asin( std::min( radius / distance, 1.0f ) ); }
				Cone through;
				if ( !common( step.cone, portal, through ) ) continue;
				const float cost = std::max( distance - radius, 0.0f );
				bool known = false;
				for ( auto& cone : seen[next[i]] ) if ( contains( cone, through ) ) { known = true; break; }
				if ( known ) { best[next[i]] = std::min( best[next[i]], cost ); continue; }
				// a region reached by many cones is looked at in one that has them all, more than seen, never less
				auto& views = seen[next[i]];
				if ( views.size() + 1 >= MAX_VIEWS ) {
					for ( auto& cone : views ) through = bounding( through, cone );
					views.clear();
				}
				views.push_back( through );
				if ( ++steps > MAX_STEPS ) { best[next[i]] = std::min( best[next[i]], cost ); continue; }
				stack.push_back( { next[i], through, cost } );
			}
		}
	}
	for ( Id id = 0; id < map.size(); ++id ) if ( best[id] <= range ) out.push_back( { id, best[id] } );
}

void limen::region::mergeScores( const limen::stl::vector<Score>& a, const limen::stl::vector<Score>& b, float scale, limen::stl::vector<Score>& out ) {
	limen::stl::unordered_map<Id, float> best;
	for ( auto& score : a ) { auto it = best.find( score.id ); if ( it == best.end() ) best.emplace( score.id, score.value ); else it->second = std::min( it->second, score.value ); }
	for ( auto& score : b ) { const float value = score.value * scale; auto it = best.find( score.id ); if ( it == best.end() ) best.emplace( score.id, value ); else it->second = std::min( it->second, value ); }
	out.clear();
	for ( auto& [id, value] : best ) out.push_back( { id, value } );
	std::sort( out.begin(), out.end(), []( const Score& l, const Score& r ) { return l.id < r.id; } );
}

pod::Vector3i limen::region::Grid::cellOf( const pod::Vector3f& position ) const {
	return { (int32_t) std::floor( ( position.x - origin.x ) / size.x + 0.5f ), (int32_t) std::floor( ( position.y - origin.y ) / size.y + 0.5f ), (int32_t) std::floor( ( position.z - origin.z ) / size.z + 0.5f ) };
}
uint64_t limen::region::Grid::key( const pod::Vector3i& cell ) const {
	return ( (uint64_t) ( cell.x + KEY_BIAS ) & 0x1FFFFF ) | ( ( (uint64_t) ( cell.y + KEY_BIAS ) & 0x1FFFFF ) << 21 ) | ( ( (uint64_t) ( cell.z + KEY_BIAS ) & 0x1FFFFF ) << 42 );
}
pod::Vector3i limen::region::Grid::cell( uint64_t key ) const {
	return { (int32_t) ( (int64_t) ( key & 0x1FFFFF ) - KEY_BIAS ), (int32_t) ( (int64_t) ( ( key >> 21 ) & 0x1FFFFF ) - KEY_BIAS ), (int32_t) ( (int64_t) ( ( key >> 42 ) & 0x1FFFFF ) - KEY_BIAS ) };
}
limen::region::Region limen::region::Grid::region( const pod::Vector3i& cell ) const {
	Region region;
	const pod::Vector3f middle = { origin.x + cell.x * size.x, origin.y + cell.y * size.y, origin.z + cell.z * size.z };
	region.anchor = middle;
	region.bounds.lo = { middle.x - size.x * 0.5f, middle.y - size.y * 0.5f, middle.z - size.z * 0.5f };
	region.bounds.hi = { middle.x + size.x * 0.5f, middle.y + size.y * 0.5f, middle.z + size.z * 0.5f };
	region.bounds.valid = true;
	return region;
}

void limen::region::scoreGrid( Map& map, const Grid& grid, const limen::stl::vector<Viewpoint>& viewpoints, const pod::Vector3f& reach, float limit, limen::stl::vector<Score>& out ) {
	out.clear();
	if ( reach.x <= 0.0f || reach.y <= 0.0f || reach.z <= 0.0f ) return;
	const float scale = std::max( limit, 0.0f );
	limen::stl::unordered_map<uint64_t, float> best;
	for ( auto& viewpoint : viewpoints ) {
		const pod::Vector3f lo = { viewpoint.position.x - reach.x * scale, viewpoint.position.y - reach.y * scale, viewpoint.position.z - reach.z * scale };
		const pod::Vector3f hi = { viewpoint.position.x + reach.x * scale, viewpoint.position.y + reach.y * scale, viewpoint.position.z + reach.z * scale };
		// one cell more each way, a face exactly at the reach is in the next cell
		const pod::Vector3i a = grid.cellOf( lo ) - pod::Vector3i{ 1, 1, 1 }, b = grid.cellOf( hi ) + pod::Vector3i{ 1, 1, 1 };
		for ( int32_t z = a.z; z <= b.z; ++z ) for ( int32_t y = a.y; y <= b.y; ++y ) for ( int32_t x = a.x; x <= b.x; ++x ) {
			const pod::Vector3i cell = { x, y, z };
			const Region box = grid.region( cell );
			const float dx = std::max( std::max( box.bounds.lo.x - viewpoint.position.x, viewpoint.position.x - box.bounds.hi.x ), 0.0f ) / reach.x;
			const float dy = std::max( std::max( box.bounds.lo.y - viewpoint.position.y, viewpoint.position.y - box.bounds.hi.y ), 0.0f ) / reach.y;
			const float dz = std::max( std::max( box.bounds.lo.z - viewpoint.position.z, viewpoint.position.z - box.bounds.hi.z ), 0.0f ) / reach.z;
			const float value = std::max( dx, std::max( dy, dz ) );
			if ( value > limit ) continue;
			const uint64_t key = grid.key( cell );
			auto it = best.find( key );
			if ( it == best.end() ) best.emplace( key, value ); else it->second = std::min( it->second, value );
		}
	}
	limen::stl::vector<std::pair<uint64_t, float>> cells( best.begin(), best.end() );
	std::sort( cells.begin(), cells.end(), []( const auto& l, const auto& r ) { return l.first < r.first; } );
	for ( auto& [key, value] : cells ) out.push_back( { map.ensure( key, grid.region( grid.cell( key ) ) ), value } );
}

void limen::region::Streamer::ensure( Id id ) {
	if ( id >= states.size() ) states.resize( (size_t) id + 1, UNLOADED );
}
size_t limen::region::Streamer::count( State of ) const {
	size_t n = 0;
	for ( uint8_t s : states ) n += s == of;
	return n;
}
limen::stl::vector<limen::region::Id> limen::region::Streamer::active() const {
	limen::stl::vector<Id> out;
	for ( Id id = 0; id < states.size(); ++id ) if ( states[id] != UNLOADED ) out.push_back( id );
	return out;
}
limen::region::Streamer::Plan limen::region::Streamer::plan( const limen::stl::vector<Score>& scores ) const {
	Plan plan;
	const float keep = std::max( settings.keep, settings.load );
	size_t size = states.size();
	for ( auto& score : scores ) if ( score.id != NONE ) size = std::max( size, (size_t) score.id + 1 );
	limen::stl::vector<float> value( size, INFINITE );
	for ( auto& score : scores ) if ( score.id != NONE ) value[score.id] = std::min( value[score.id], score.value );

	// wanted regions that are not there, nearest first, by id on ties for a stable plan
	limen::stl::vector<Id> wanted;
	for ( Id id = 0; id < size; ++id ) if ( value[id] <= settings.load && state( id ) == UNLOADED ) wanted.push_back( id );
	std::sort( wanted.begin(), wanted.end(), [&]( Id l, Id r ) { return value[l] != value[r] ? value[l] < value[r] : l < r; } );
	if ( settings.maxLoads > 0 && wanted.size() > settings.maxLoads ) { wanted.resize( settings.maxLoads ); plan.more = true; }
	plan.load = std::move( wanted );

	limen::stl::vector<Id> gone;
	for ( Id id = 0; id < states.size(); ++id ) if ( states[id] == RESIDENT && value[id] > keep ) gone.push_back( id );
	std::sort( gone.begin(), gone.end(), [&]( Id l, Id r ) { return value[l] != value[r] ? value[l] > value[r] : l < r; } );
	plan.unload = std::move( gone );
	return plan;
}

limen::region::Streamer::Plan limen::region::Streamer::update( const limen::stl::vector<Score>& scores, Provider& provider ) {
	Plan plan = this->plan( scores );
	for ( Id id : plan.unload ) {
		states[id] = UNLOADING;
		provider.unload( id );
	}
	for ( Id id : plan.load ) {
		ensure( id );
		states[id] = LOADING;
		provider.load( id );
	}
	return plan;
}

void limen::region::Streamer::loaded( Id id ) {
	if ( state( id ) == LOADING ) states[id] = RESIDENT;
}
void limen::region::Streamer::unloaded( Id id ) {
	if ( state( id ) == UNLOADING ) states[id] = UNLOADED;
}
void limen::region::Streamer::forget( Id id ) {
	if ( id < states.size() ) states[id] = UNLOADED;
}
