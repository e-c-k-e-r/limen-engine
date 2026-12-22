#include <limen/utils/mesh/polymesh.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <cmath>

// the topology's making and taking apart follows OpenMesh's (add_face, delete_face): a vertex's halves out of it are one ring (next of opposite), its open
// sides' halves linked round the gaps between its fans, its `edge` an open one where it has one
namespace {
	typedef pod::Vector3f V3;
	typedef pod::Vector2f V2;
	typedef pod::PolyMesh Mesh;
	using limen::polymesh::opposite;
	using limen::polymesh::edgeOf;

	float length( const V3& v ) { return std::sqrt( limen::vector::dot( v, v ) ); }
	V3 unit( const V3& v ) { const float l = length( v ); return l > 1.0e-20f ? v * ( 1.0f / l ) : V3{ 0, 0, 0 }; }
	float cross2( const V2& a, const V2& b ) { return a.x * b.y - a.y * b.x; }
	// twice the area of a loop of points, along its normal (Newell's)
	V3 newell( const limen::stl::vector<V3>& points ) {
		V3 sum = { 0, 0, 0 };
		for ( size_t i = 0, n = points.size(); i < n; ++i ) {
			const V3& a = points[i];
			const V3& b = points[( i + 1 ) % n];
			sum.x += ( a.y - b.y ) * ( a.z + b.z );
			sum.y += ( a.z - b.z ) * ( a.x + b.x );
			sum.z += ( a.x - b.x ) * ( a.y + b.y );
		}
		return sum;
	}
	limen::stl::vector<V3> positionsOf( const Mesh& mesh, int32_t face ) {
		limen::stl::vector<V3> points;
		for ( const auto v : limen::polymesh::verticesOf( mesh, face ) ) points.emplace_back( mesh.vertices[v].position );
		return points;
	}
	bool live( const Mesh& mesh, int32_t half ) { return half >= 0 && (size_t) half < mesh.halves.size() && !mesh.edges[edgeOf( half )].gone; }
	bool liveFace( const Mesh& mesh, int32_t face ) { return face >= 0 && (size_t) face < mesh.faces.size() && !mesh.faces[face].gone; }
	bool liveVertex( const Mesh& mesh, int32_t vertex ) { return vertex >= 0 && (size_t) vertex < mesh.vertices.size() && !mesh.vertices[vertex].gone; }

	void join( Mesh& mesh, int32_t a, int32_t b ) { mesh.halves[a].next = b; mesh.halves[b].prev = a; }
	// an edge from a to b: its half that way (the other is the next one)
	int32_t newEdge( Mesh& mesh, int32_t a, int32_t b ) {
		const int32_t half = (int32_t) mesh.halves.size();
		mesh.halves.emplace_back( pod::PolyMesh::HalfEdge{ b } );
		mesh.halves.emplace_back( pod::PolyMesh::HalfEdge{ a } );
		mesh.edges.emplace_back();
		return half;
	}
	// its `edge` an open one, where it has one
	void adjust( Mesh& mesh, int32_t vertex ) {
		auto& v = mesh.vertices[vertex];
		if ( v.edge < 0 ) return;
		int32_t half = v.edge;
		size_t guard = 0;
		do {
			if ( mesh.halves[half].face < 0 ) { v.edge = half; return; }
			half = mesh.halves[opposite( half )].next;
		} while ( half != v.edge && ++guard < mesh.halves.size() );
	}

	// a polygon's ears cut off, the best shaped first (a sliver last): corners into `points` (counter-clockwise), three a triangle
	void ears( const limen::stl::vector<V2>& points, limen::stl::vector<uint32_t>& out ) {
		const size_t n = points.size();
		if ( n < 3 ) return;
		V2 lo = points[0], hi = points[0];
		for ( const auto& p : points ) { lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ) }; hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ) }; }
		const float eps = 1.0e-9f * std::max( 1.0e-12f, ( hi.x - lo.x ) * ( hi.x - lo.x ) + ( hi.y - lo.y ) * ( hi.y - lo.y ) );
		const auto inside = [&]( const V2& p, const V2& a, const V2& b, const V2& c ) { // (on its sides too)
			return cross2( b - a, p - a ) >= -eps && cross2( c - b, p - b ) >= -eps && cross2( a - c, p - c ) >= -eps;
		};
		const auto emit = [&]( uint32_t a, uint32_t b, uint32_t c ) {
			if ( std::fabs( cross2( points[b] - points[a], points[c] - points[b] ) ) <= eps ) return; // (no area)
			out.insert( out.end(), { a, b, c } );
		};
		limen::stl::vector<uint32_t> left( n );
		for ( size_t i = 0; i < n; ++i ) left[i] = (uint32_t) i;
		while ( left.size() > 3 ) {
			const size_t m = left.size();
			int32_t best = -1;
			float quality = -INFINITY;
			for ( size_t k = 0; k < m; ++k ) {
				const uint32_t a = left[( k + m - 1 ) % m], b = left[k], c = left[( k + 1 ) % m];
				const V2 ab = points[b] - points[a], bc = points[c] - points[b], ca = points[a] - points[c];
				const float turn = cross2( ab, bc );
				if ( turn <= eps ) continue;
				bool blocked = false;
				for ( const auto j : left ) {
					if ( j == a || j == b || j == c ) continue;
					const V2& p = points[j];
					if ( ( p.x == points[a].x && p.y == points[a].y ) || ( p.x == points[b].x && p.y == points[b].y ) || ( p.x == points[c].x && p.y == points[c].y ) ) continue;
					if ( inside( p, points[a], points[b], points[c] ) ) { blocked = true; break; }
				}
				if ( blocked ) continue;
				const float q = turn / ( limen::vector::dot( ab, ab ) + limen::vector::dot( bc, bc ) + limen::vector::dot( ca, ca ) );
				if ( q > quality ) { quality = q; best = (int32_t) k; }
			}
			// (no clean ear: a face that is not simple, or flat to a line; the corner that turns most)
			if ( best < 0 ) {
				float most = -INFINITY;
				for ( size_t k = 0; k < m; ++k ) {
					const float turn = cross2( points[left[k]] - points[left[( k + m - 1 ) % m]], points[left[( k + 1 ) % m]] - points[left[k]] );
					if ( turn > most ) { most = turn; best = (int32_t) k; }
				}
			}
			emit( left[( best + m - 1 ) % m], left[best], left[( best + 1 ) % m] );
			left.erase( left.begin() + best );
		}
		emit( left[0], left[1], left[2] );
	}
	// a corner's angle: between the half into it and the next
	float angleAt( const Mesh& mesh, int32_t half ) {
		const V3& at = mesh.vertices[mesh.halves[half].vertex].position;
		const V3 a = unit( mesh.vertices[limen::polymesh::from( mesh, half )].position - at );
		const V3 b = unit( mesh.vertices[mesh.halves[mesh.halves[half].next].vertex].position - at );
		return std::acos( std::clamp( limen::vector::dot( a, b ), -1.0f, 1.0f ) );
	}
	// a corner's normal (the half into it): its face's, with those of the faces it meets smoothly round it (each by its corner's angle)
	V3 cornerNormal( const Mesh& mesh, int32_t half, const limen::stl::vector<V3>& normals ) {
		const int32_t face = mesh.halves[half].face;
		V3 sum = normals[face] * angleAt( mesh, half );
		limen::stl::vector<int32_t> seen = { face };
		bool round = false;
		int32_t at = half;
		for ( size_t guard = 0; guard < mesh.halves.size(); ++guard ) { // (one way: across the edge out of it)
			const int32_t out = mesh.halves[at].next;
			if ( !limen::polymesh::smooth( mesh, out ) ) break;
			const int32_t in = opposite( out );
			const int32_t f = mesh.halves[in].face;
			if ( f == face ) { round = true; break; }
			if ( std::find( seen.begin(), seen.end(), f ) != seen.end() ) break;
			seen.emplace_back( f );
			sum = sum + normals[f] * angleAt( mesh, in );
			at = in;
		}
		at = half;
		for ( size_t guard = 0; !round && guard < mesh.halves.size(); ++guard ) { // (the other: across the edge into it)
			if ( !limen::polymesh::smooth( mesh, at ) ) break;
			const int32_t out = opposite( at );
			const int32_t f = mesh.halves[out].face;
			if ( std::find( seen.begin(), seen.end(), f ) != seen.end() ) break;
			seen.emplace_back( f );
			const int32_t in = mesh.halves[out].prev;
			sum = sum + normals[f] * angleAt( mesh, in );
			at = in;
		}
		const V3 n = unit( sum );
		return limen::vector::dot( n, n ) > 0 ? n : normals[face];
	}
	// a face to rebuild: its corners, material, mapping, the face whose place it takes (its index kept, so a selection of it stays), -1 a new one
	struct Loop {
		limen::stl::vector<int32_t> vertices;
		int32_t material = -1;
		pod::PolyMesh::Mapping mapping;
		bool mapped = true; // (false: the world's, as addFace gives it)
		int32_t place = -1;
	};
	Loop loopOf( const Mesh& mesh, int32_t face, limen::stl::vector<int32_t> vertices, bool again = true ) { return { std::move( vertices ), mesh.faces[face].material, mesh.faces[face].mapping, true, again ? face : -1 }; }
	// faces taken out and `loops` added in their place, in `work` (a copy: the caller keeps it only on true; false when a loop cannot be a face);
	// edge smoothing kept by its ends, or by theirs in `renamed` (a vertex's new one, -1 itself); a vertex left with no face by it goes; `added` the new faces
	bool remake( Mesh& work, const limen::stl::vector<int32_t>& out, const limen::stl::vector<Loop>& loops, const limen::stl::vector<int32_t>& renamed = {}, limen::stl::vector<int32_t>* added = NULL ) {
		struct SmoothEdge { int32_t a, b; pod::PolyMesh::Smooth smooth; };
		limen::stl::vector<SmoothEdge> smoothEdges;
		for ( size_t e = 0; e < work.edges.size(); ++e ) if ( !work.edges[e].gone && work.edges[e].smooth != pod::PolyMesh::DEFAULT ) smoothEdges.push_back( { work.halves[e * 2 + 1].vertex, work.halves[e * 2].vertex, work.edges[e].smooth } );
		limen::stl::vector<bool> had( work.vertices.size(), false );
		for ( size_t v = 0; v < work.vertices.size(); ++v ) had[v] = !work.vertices[v].gone && work.vertices[v].edge >= 0;
		for ( const auto face : out ) limen::polymesh::removeFace( work, face, true );
		for ( const auto& loop : loops ) {
			int32_t face = limen::polymesh::addFace( work, loop.vertices, loop.material );
			if ( face < 0 ) return false;
			if ( loop.place >= 0 && work.faces[loop.place].gone ) { // (added last: moved into the place it takes)
				work.faces[loop.place] = work.faces[face];
				work.faces.pop_back();
				face = loop.place;
				for ( const auto half : limen::polymesh::halvesOf( work, face ) ) work.halves[half].face = face;
			}
			if ( loop.mapped ) work.faces[face].mapping = loop.mapping;
			if ( added ) added->emplace_back( face );
		}
		const auto nameOf = [&]( int32_t v ) { return (size_t) v < renamed.size() && renamed[v] >= 0 ? renamed[v] : v; };
		for ( const auto& s : smoothEdges ) for ( const auto& [ a, b ] : { std::pair<int32_t, int32_t>{ s.a, s.b }, { nameOf( s.a ), nameOf( s.b ) } } ) {
			if ( !liveVertex( work, a ) || !liveVertex( work, b ) ) continue;
			const int32_t half = limen::polymesh::find( work, a, b );
			if ( half >= 0 && work.edges[edgeOf( half )].smooth == pod::PolyMesh::DEFAULT ) work.edges[edgeOf( half )].smooth = s.smooth;
		}
		for ( size_t v = 0; v < had.size(); ++v ) if ( had[v] && work.vertices[v].edge < 0 ) work.vertices[v].gone = true;
		return true;
	}
	// a face's corners from one of its halves' end on round (that half's `from` last)
	limen::stl::vector<int32_t> roundFrom( const Mesh& mesh, int32_t half ) {
		limen::stl::vector<int32_t> vertices;
		int32_t at = half;
		do {
			vertices.emplace_back( mesh.halves[at].vertex );
			at = mesh.halves[at].next;
		} while ( at != half && vertices.size() <= mesh.halves.size() );
		return vertices;
	}
	bool liveEdge( const Mesh& mesh, int32_t edge ) { return edge >= 0 && (size_t) edge < mesh.edges.size() && !mesh.edges[edge].gone; }
}

int32_t limen::polymesh::from( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[opposite( half )].vertex; }
int32_t limen::polymesh::to( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[half].vertex; }
bool limen::polymesh::open( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[half].face < 0; }
bool limen::polymesh::onEdge( const pod::PolyMesh& mesh, int32_t vertex ) {
	const int32_t half = mesh.vertices[vertex].edge;
	return half < 0 || mesh.halves[half].face < 0;
}
int32_t limen::polymesh::find( const pod::PolyMesh& mesh, int32_t a, int32_t b ) {
	const int32_t first = mesh.vertices[a].edge;
	if ( first < 0 ) return -1;
	int32_t half = first;
	size_t guard = 0;
	do {
		if ( mesh.halves[half].vertex == b ) return half;
		half = mesh.halves[opposite( half )].next;
	} while ( half != first && ++guard < mesh.halves.size() );
	return -1;
}
limen::stl::vector<int32_t> limen::polymesh::halvesOf( const pod::PolyMesh& mesh, int32_t face ) {
	limen::stl::vector<int32_t> halves;
	if ( !::liveFace( mesh, face ) ) return halves;
	const int32_t first = mesh.faces[face].edge;
	int32_t half = first;
	do {
		halves.emplace_back( half );
		half = mesh.halves[half].next;
	} while ( half != first && half >= 0 && halves.size() <= mesh.halves.size() );
	return halves;
}
limen::stl::vector<int32_t> limen::polymesh::verticesOf( const pod::PolyMesh& mesh, int32_t face ) {
	auto halves = limen::polymesh::halvesOf( mesh, face );
	for ( auto& half : halves ) half = mesh.halves[half].vertex;
	return halves;
}
limen::stl::vector<int32_t> limen::polymesh::outgoing( const pod::PolyMesh& mesh, int32_t vertex ) {
	limen::stl::vector<int32_t> halves;
	const int32_t first = mesh.vertices[vertex].edge;
	if ( first < 0 ) return halves;
	int32_t half = first;
	do {
		halves.emplace_back( half );
		half = mesh.halves[opposite( half )].next;
	} while ( half != first && halves.size() <= mesh.halves.size() );
	return halves;
}
size_t limen::polymesh::count( const pod::PolyMesh& mesh, int32_t& vertices, int32_t& edges, int32_t& faces ) {
	vertices = edges = faces = 0;
	size_t open = 0;
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) ++vertices;
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) {
		++edges;
		for ( int32_t h = 0; h < 2; ++h ) if ( mesh.halves[e * 2 + h].face < 0 ) ++open;
	}
	for ( const auto& f : mesh.faces ) if ( !f.gone ) ++faces;
	return open;
}

int32_t limen::polymesh::addVertex( pod::PolyMesh& mesh, const pod::Vector3f& position ) {
	mesh.vertices.emplace_back( pod::PolyMesh::Vertex{ position } );
	return (int32_t) mesh.vertices.size() - 1;
}
int32_t limen::polymesh::addFace( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& vertices, int32_t material ) {
	const size_t n = vertices.size();
	if ( n < 3 ) return -1;
	for ( size_t i = 0; i < n; ++i ) {
		if ( !::liveVertex( mesh, vertices[i] ) ) return -1;
		for ( size_t j = 0; j < i; ++j ) if ( vertices[j] == vertices[i] ) return -1;
	}
	struct Side { int32_t half = -1; bool fresh = true, adjust = false; };
	limen::stl::vector<Side> sides( n );
	for ( size_t i = 0; i < n; ++i ) {
		if ( !limen::polymesh::onEdge( mesh, vertices[i] ) ) return -1; // (between faces all round: no gap for it)
		const int32_t half = limen::polymesh::find( mesh, vertices[i], vertices[( i + 1 ) % n] );
		if ( half >= 0 && mesh.halves[half].face >= 0 ) return -1; // (that way round is a face's already)
		sides[i].half = half;
		sides[i].fresh = half < 0;
	}
	// two of its edges there already that do not follow each other round their vertex: what is between them moved to another gap round it
	struct Was { int32_t half, next, prev; };
	limen::stl::vector<Was> was; // (what is relinked, put back if it cannot be)
	const auto relink = [&]( int32_t a, int32_t b ) {
		was.push_back( { a, mesh.halves[a].next, mesh.halves[a].prev } );
		was.push_back( { b, mesh.halves[b].next, mesh.halves[b].prev } );
		::join( mesh, a, b );
	};
	for ( size_t i = 0; i < n; ++i ) {
		const size_t ii = ( i + 1 ) % n;
		if ( sides[i].fresh || sides[ii].fresh ) continue;
		const int32_t innerPrev = sides[i].half, innerNext = sides[ii].half;
		if ( mesh.halves[innerPrev].next == innerNext ) continue;
		int32_t boundaryPrev = opposite( innerNext );
		size_t guard = 0;
		do boundaryPrev = opposite( mesh.halves[boundaryPrev].next );
		while ( mesh.halves[boundaryPrev].face >= 0 && ++guard <= mesh.halves.size() );
		if ( boundaryPrev == innerPrev || mesh.halves[boundaryPrev].face >= 0 ) {
			for ( auto it = was.rbegin(); it != was.rend(); ++it ) { mesh.halves[it->half].next = it->next; mesh.halves[it->half].prev = it->prev; }
			return -1;
		}
		const int32_t boundaryNext = mesh.halves[boundaryPrev].next;
		const int32_t patchStart = mesh.halves[innerPrev].next, patchEnd = mesh.halves[innerNext].prev;
		relink( boundaryPrev, patchStart );
		relink( patchEnd, boundaryNext );
		relink( innerPrev, innerNext );
	}
	for ( size_t i = 0; i < n; ++i ) if ( sides[i].fresh ) sides[i].half = ::newEdge( mesh, vertices[i], vertices[( i + 1 ) % n] );

	const int32_t face = (int32_t) mesh.faces.size();
	mesh.faces.emplace_back();
	mesh.faces[face].edge = sides[n - 1].half;
	mesh.faces[face].material = material;
	// (its halves' links, and the open sides' round them, set after: what is read here is as it was)
	limen::stl::vector<std::pair<int32_t, int32_t>> links;
	for ( size_t i = 0; i < n; ++i ) {
		const size_t ii = ( i + 1 ) % n;
		const int32_t vertex = vertices[ii];
		const int32_t innerPrev = sides[i].half, innerNext = sides[ii].half;
		const int id = ( sides[i].fresh ? 1 : 0 ) | ( sides[ii].fresh ? 2 : 0 );
		if ( id ) {
			const int32_t outerPrev = opposite( innerNext ), outerNext = opposite( innerPrev );
			if ( id == 1 ) { // (the edge into it is new, the one out was there)
				links.emplace_back( mesh.halves[innerNext].prev, outerNext );
				mesh.vertices[vertex].edge = outerNext;
			} else if ( id == 2 ) { // (the edge out of it is new)
				const int32_t boundaryNext = mesh.halves[innerPrev].next;
				links.emplace_back( outerPrev, boundaryNext );
				mesh.vertices[vertex].edge = boundaryNext;
			} else if ( mesh.vertices[vertex].edge < 0 ) { // (both: a vertex alone till now)
				mesh.vertices[vertex].edge = outerNext;
				links.emplace_back( outerPrev, outerNext );
			} else { // (both: into the gap at its open half)
				const int32_t boundaryNext = mesh.vertices[vertex].edge, boundaryPrev = mesh.halves[boundaryNext].prev;
				links.emplace_back( boundaryPrev, outerNext );
				links.emplace_back( outerPrev, boundaryNext );
			}
			links.emplace_back( innerPrev, innerNext );
		} else sides[ii].adjust = mesh.vertices[vertex].edge == innerNext;
		mesh.halves[sides[i].half].face = face;
	}
	for ( const auto& [ a, b ] : links ) ::join( mesh, a, b );
	for ( size_t i = 0; i < n; ++i ) if ( sides[i].adjust ) ::adjust( mesh, vertices[i] );
	mesh.faces[face].mapping = limen::polymesh::mappingOf( limen::polymesh::normal( mesh, face ) );
	return face;
}
void limen::polymesh::removeFace( pod::PolyMesh& mesh, int32_t face, bool keepVertices ) {
	if ( !::liveFace( mesh, face ) ) return;
	limen::stl::vector<int32_t> dead, around;
	for ( const auto half : limen::polymesh::halvesOf( mesh, face ) ) {
		mesh.halves[half].face = -1;
		if ( mesh.halves[opposite( half )].face < 0 ) dead.emplace_back( edgeOf( half ) );
		around.emplace_back( mesh.halves[half].vertex );
	}
	mesh.faces[face].gone = true;
	mesh.faces[face].edge = -1;
	// (an edge of no face now: its halves taken out of the rings round its ends, a vertex left alone with it)
	for ( const auto e : dead ) {
		const int32_t h0 = e * 2, h1 = e * 2 + 1;
		const int32_t v0 = mesh.halves[h0].vertex, next0 = mesh.halves[h0].next, prev0 = mesh.halves[h0].prev;
		const int32_t v1 = mesh.halves[h1].vertex, next1 = mesh.halves[h1].next, prev1 = mesh.halves[h1].prev;
		::join( mesh, prev0, next1 );
		::join( mesh, prev1, next0 );
		mesh.edges[e].gone = true;
		const auto alone = [&]( int32_t vertex, int32_t was, int32_t next, int32_t self ) {
			if ( mesh.vertices[vertex].edge != was ) return;
			if ( next == self ) { mesh.vertices[vertex].edge = -1; if ( !keepVertices ) mesh.vertices[vertex].gone = true; }
			else mesh.vertices[vertex].edge = next;
		};
		alone( v0, h1, next0, h1 );
		alone( v1, h0, next1, h0 );
	}
	for ( const auto vertex : around ) if ( !mesh.vertices[vertex].gone ) ::adjust( mesh, vertex );
}
void limen::polymesh::removeVertex( pod::PolyMesh& mesh, int32_t vertex ) {
	if ( !::liveVertex( mesh, vertex ) ) return;
	limen::stl::vector<int32_t> faces;
	for ( const auto half : limen::polymesh::outgoing( mesh, vertex ) ) {
		const int32_t face = mesh.halves[half].face;
		if ( face >= 0 && std::find( faces.begin(), faces.end(), face ) == faces.end() ) faces.emplace_back( face );
	}
	for ( const auto face : faces ) limen::polymesh::removeFace( mesh, face );
	mesh.vertices[vertex].gone = true;
	mesh.vertices[vertex].edge = -1;
}
void limen::polymesh::compact( pod::PolyMesh& mesh ) {
	limen::stl::vector<int32_t> vertices( mesh.vertices.size(), -1 ), edges( mesh.edges.size(), -1 ), faces( mesh.faces.size(), -1 );
	pod::PolyMesh out;
	out.materials = mesh.materials;
	out.smoothing = mesh.smoothing;
	for ( size_t i = 0; i < mesh.vertices.size(); ++i ) if ( !mesh.vertices[i].gone ) { vertices[i] = (int32_t) out.vertices.size(); out.vertices.emplace_back( mesh.vertices[i] ); }
	for ( size_t i = 0; i < mesh.edges.size(); ++i ) if ( !mesh.edges[i].gone ) {
		edges[i] = (int32_t) out.edges.size();
		out.edges.emplace_back( mesh.edges[i] );
		out.halves.emplace_back( mesh.halves[i * 2] );
		out.halves.emplace_back( mesh.halves[i * 2 + 1] );
	}
	for ( size_t i = 0; i < mesh.faces.size(); ++i ) if ( !mesh.faces[i].gone ) { faces[i] = (int32_t) out.faces.size(); out.faces.emplace_back( mesh.faces[i] ); }
	const auto half = [&]( int32_t h ) { return h < 0 || edges[edgeOf( h )] < 0 ? -1 : edges[edgeOf( h )] * 2 + ( h & 1 ); };
	for ( auto& v : out.vertices ) v.edge = half( v.edge );
	for ( auto& h : out.halves ) {
		h.vertex = h.vertex < 0 ? -1 : vertices[h.vertex];
		h.next = half( h.next );
		h.prev = half( h.prev );
		h.face = h.face < 0 ? -1 : faces[h.face];
	}
	for ( auto& f : out.faces ) f.edge = half( f.edge );
	mesh = std::move( out );
}
void limen::polymesh::flip( pod::PolyMesh& mesh ) {
	pod::PolyMesh out;
	out.materials = mesh.materials;
	out.smoothing = mesh.smoothing;
	limen::stl::vector<int32_t> index( mesh.vertices.size(), -1 );
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) { index[v] = limen::polymesh::addVertex( out, mesh.vertices[v].position ); out.vertices[index[v]].paint = mesh.vertices[v].paint; }
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		auto loop = limen::polymesh::verticesOf( mesh, (int32_t) f );
		std::reverse( loop.begin(), loop.end() );
		for ( auto& v : loop ) v = index[v];
		const int32_t face = limen::polymesh::addFace( out, loop, mesh.faces[f].material );
		if ( face >= 0 ) out.faces[face].mapping = mesh.faces[f].mapping;
	}
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone && mesh.edges[e].smooth != pod::PolyMesh::DEFAULT ) {
		const int32_t half = limen::polymesh::find( out, index[mesh.halves[e * 2].vertex], index[mesh.halves[e * 2 + 1].vertex] );
		if ( half >= 0 ) out.edges[edgeOf( half )].smooth = mesh.edges[e].smooth;
	}
	mesh = std::move( out );
}
int32_t limen::polymesh::material( pod::PolyMesh& mesh, const limen::stl::string& name ) {
	for ( size_t i = 0; i < mesh.materials.size(); ++i ) if ( mesh.materials[i] == name ) return (int32_t) i;
	mesh.materials.emplace_back( name );
	return (int32_t) mesh.materials.size() - 1;
}

bool limen::polymesh::extrude( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, const pod::Vector3f& offset, limen::stl::vector<int32_t>* added ) {
	limen::stl::vector<int32_t> region;
	for ( const auto face : faces ) {
		if ( !::liveFace( mesh, face ) ) return false;
		if ( std::find( region.begin(), region.end(), face ) == region.end() ) region.emplace_back( face );
	}
	if ( region.empty() ) return false;
	const auto inRegion = [&]( int32_t face ) { return face >= 0 && std::find( region.begin(), region.end(), face ) != region.end(); };
	// its rim: its halves whose other side is not of it (open, or another face's)
	limen::stl::vector<int32_t> rim;
	for ( const auto face : region ) for ( const auto half : limen::polymesh::halvesOf( mesh, face ) ) if ( !inRegion( mesh.halves[opposite( half )].face ) ) rim.emplace_back( half );
	Mesh work = mesh;
	// (a vertex on its rim: a new one moved, the old one kept by its walls and what is outside it; one within it moved)
	limen::stl::vector<int32_t> renamed( mesh.vertices.size(), -1 );
	for ( const auto half : rim ) for ( const auto v : { limen::polymesh::from( mesh, half ), limen::polymesh::to( mesh, half ) } ) {
		if ( renamed[v] < 0 ) { renamed[v] = limen::polymesh::addVertex( work, mesh.vertices[v].position + offset ); work.vertices[renamed[v]].paint = mesh.vertices[v].paint; }
	}
	limen::stl::vector<bool> moved( mesh.vertices.size(), false );
	limen::stl::vector<::Loop> loops;
	for ( const auto face : region ) {
		auto vertices = limen::polymesh::verticesOf( mesh, face );
		for ( auto& v : vertices ) {
			if ( renamed[v] >= 0 ) { v = renamed[v]; continue; }
			if ( !moved[v] ) { work.vertices[v].position = work.vertices[v].position + offset; moved[v] = true; }
		}
		loops.emplace_back( ::loopOf( mesh, face, std::move( vertices ) ) );
	}
	const size_t walls = loops.size();
	for ( const auto half : rim ) {
		const int32_t a = limen::polymesh::from( mesh, half ), b = limen::polymesh::to( mesh, half );
		::Loop wall = ::loopOf( mesh, mesh.halves[half].face, { a, b, renamed[b], renamed[a] }, false );
		wall.mapped = false;
		loops.emplace_back( std::move( wall ) );
	}
	limen::stl::vector<int32_t> faced;
	if ( !::remake( work, region, loops, renamed, &faced ) ) return false;
	// (a wall's texture the world's, as big as its face's)
	for ( size_t i = walls; i < faced.size(); ++i ) work.faces[faced[i]].mapping.scale = loops[i].mapping.scale;
	if ( added ) added->assign( faced.begin() + walls, faced.end() );
	mesh = std::move( work );
	return true;
}
int32_t limen::polymesh::merge( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& vertices ) {
	limen::stl::vector<int32_t> those;
	for ( const auto v : vertices ) {
		if ( !::liveVertex( mesh, v ) ) return -1;
		if ( std::find( those.begin(), those.end(), v ) == those.end() ) those.emplace_back( v );
	}
	if ( those.empty() ) return -1;
	const int32_t one = those.front();
	if ( those.size() == 1 ) return one;
	V3 middle = { 0, 0, 0 };
	float paint = 0;
	for ( const auto v : those ) { middle = middle + mesh.vertices[v].position; paint += mesh.vertices[v].paint; }
	middle = middle * ( 1.0f / those.size() );
	limen::stl::vector<int32_t> renamed( mesh.vertices.size(), -1 ), faces;
	for ( const auto v : those ) {
		renamed[v] = one;
		for ( const auto half : limen::polymesh::outgoing( mesh, v ) ) {
			const int32_t face = mesh.halves[half].face;
			if ( face >= 0 && std::find( faces.begin(), faces.end(), face ) == faces.end() ) faces.emplace_back( face );
		}
	}
	limen::stl::vector<::Loop> loops;
	for ( const auto face : faces ) {
		limen::stl::vector<int32_t> loop;
		for ( auto v : limen::polymesh::verticesOf( mesh, face ) ) {
			if ( renamed[v] >= 0 ) v = renamed[v];
			if ( loop.empty() || loop.back() != v ) loop.emplace_back( v );
		}
		while ( loop.size() > 1 && loop.back() == loop.front() ) loop.pop_back();
		if ( loop.size() >= 3 ) loops.emplace_back( ::loopOf( mesh, face, std::move( loop ) ) ); // (fewer: it goes)
	}
	Mesh work = mesh;
	work.vertices[one].position = middle;
	work.vertices[one].paint = paint / those.size();
	if ( !::remake( work, faces, loops, renamed ) ) return -1;
	for ( const auto v : those ) if ( v != one ) { work.vertices[v].gone = true; work.vertices[v].edge = -1; }
	work.vertices[one].gone = false; // (alone, when every face it was of went)
	mesh = std::move( work );
	return one;
}
int32_t limen::polymesh::collapse( pod::PolyMesh& mesh, int32_t edge ) {
	if ( !::liveEdge( mesh, edge ) ) return -1;
	return limen::polymesh::merge( mesh, { mesh.halves[edge * 2 + 1].vertex, mesh.halves[edge * 2].vertex } );
}
int32_t limen::polymesh::split( pod::PolyMesh& mesh, int32_t edge, float t ) {
	if ( !::liveEdge( mesh, edge ) || !( t > 0 && t < 1 ) ) return -1;
	const int32_t a = mesh.halves[edge * 2 + 1].vertex, b = mesh.halves[edge * 2].vertex;
	const auto smooth = mesh.edges[edge].smooth;
	Mesh work = mesh;
	const int32_t v = limen::polymesh::addVertex( work, mesh.vertices[a].position + ( mesh.vertices[b].position - mesh.vertices[a].position ) * t );
	work.vertices[v].paint = mesh.vertices[a].paint + ( mesh.vertices[b].paint - mesh.vertices[a].paint ) * t;
	limen::stl::vector<int32_t> faces;
	limen::stl::vector<::Loop> loops;
	for ( const int32_t half : { edge * 2, edge * 2 + 1 } ) {
		const int32_t face = mesh.halves[half].face;
		if ( face < 0 ) continue;
		auto loop = ::roundFrom( mesh, half ); // (from its end round to its start: the new one after its start)
		loop.emplace_back( v );
		faces.emplace_back( face );
		loops.emplace_back( ::loopOf( mesh, face, std::move( loop ) ) );
	}
	if ( !::remake( work, faces, loops ) ) return -1;
	for ( const auto& [ x, y ] : { std::pair<int32_t, int32_t>{ a, v }, { v, b } } ) {
		const int32_t half = limen::polymesh::find( work, x, y );
		if ( half >= 0 ) work.edges[edgeOf( half )].smooth = smooth;
	}
	mesh = std::move( work );
	return v;
}
bool limen::polymesh::connect( pod::PolyMesh& mesh, int32_t a, int32_t b ) {
	if ( !::liveVertex( mesh, a ) || !::liveVertex( mesh, b ) || a == b || limen::polymesh::find( mesh, a, b ) >= 0 ) return false;
	for ( const auto out : limen::polymesh::outgoing( mesh, a ) ) {
		const int32_t face = mesh.halves[out].face;
		if ( face < 0 ) continue;
		const auto loop = ::roundFrom( mesh, out ); // (b's from a's next on, a last)
		const auto at = std::find( loop.begin(), loop.end(), b );
		if ( at == loop.end() ) continue;
		limen::stl::vector<int32_t> one( loop.begin(), at + 1 ), other( at, loop.end() );
		one.insert( one.begin(), a );
		Mesh work = mesh;
		if ( !::remake( work, { face }, { ::loopOf( mesh, face, std::move( one ) ), ::loopOf( mesh, face, std::move( other ), false ) } ) ) return false;
		mesh = std::move( work );
		return true;
	}
	return false;
}
bool limen::polymesh::dissolve( pod::PolyMesh& mesh, int32_t edge ) {
	if ( !::liveEdge( mesh, edge ) ) return false;
	const int32_t half = edge * 2, other = edge * 2 + 1;
	const int32_t face = mesh.halves[half].face, beside = mesh.halves[other].face;
	if ( face < 0 || beside < 0 || face == beside ) return false;
	auto loop = ::roundFrom( mesh, half ); // (its end round to its start)
	const auto rest = ::roundFrom( mesh, other ); // (its start round to its end)
	loop.insert( loop.end(), rest.begin() + 1, rest.end() - 1 );
	Mesh work = mesh;
	if ( !::remake( work, { face, beside }, { ::loopOf( mesh, face, std::move( loop ) ) } ) ) return false;
	mesh = std::move( work );
	return true;
}

bool limen::polymesh::clip( pod::PolyMesh& mesh, const pod::Vector3f& point, const pod::Vector3f& normal, int keep, bool cap ) {
	const V3 n = ::unit( normal );
	if ( limen::vector::dot( n, n ) <= 0 ) return false;
	Mesh work = mesh;
	float extent = 1;
	for ( const auto& v : work.vertices ) if ( !v.gone ) extent = std::max( extent, ::length( v.position - point ) );
	const float eps = 1.0e-5f * extent;
	const auto side = [&]( int32_t v ) { return limen::vector::dot( work.vertices[v].position - point, n ); };
	// (an edge across it cut where it crosses; rebuilding a cut's faces can recreate their open sides' edges, so repeat till none is left)
	for ( size_t guard = 0, cut = 1; cut && guard < 4; ++guard ) {
		cut = 0;
		for ( size_t e = 0; e < work.edges.size(); ++e ) if ( !work.edges[e].gone ) {
			const float da = side( work.halves[e * 2 + 1].vertex ), db = side( work.halves[e * 2].vertex );
			if ( !( ( da < -eps && db > eps ) || ( da > eps && db < -eps ) ) ) continue;
			if ( limen::polymesh::split( work, (int32_t) e, da / ( da - db ) ) < 0 ) return false;
			++cut;
		}
	}
	// (a face across it cut between its corners on it, in order along the cut)
	const auto across = [&]( int32_t face, limen::stl::vector<int32_t>& on ) {
		bool front = false, back = false;
		on.clear();
		for ( const auto v : limen::polymesh::verticesOf( work, face ) ) {
			const float d = side( v );
			if ( d > eps ) front = true; else if ( d < -eps ) back = true; else on.emplace_back( v );
		}
		return front && back;
	};
	limen::stl::vector<int32_t> on;
	for ( size_t guard = 0; guard <= work.faces.size() * 2; ++guard ) {
		bool cut = false;
		for ( size_t f = 0; f < work.faces.size() && !cut; ++f ) if ( !work.faces[f].gone && across( (int32_t) f, on ) ) {
			const V3 along = limen::vector::cross( n, limen::polymesh::normal( work, (int32_t) f ) );
			std::sort( on.begin(), on.end(), [&]( int32_t a, int32_t b ) { return limen::vector::dot( work.vertices[a].position, along ) < limen::vector::dot( work.vertices[b].position, along ); } );
			for ( size_t k = 0; k + 1 < on.size() && !cut; k += 2 ) cut = limen::polymesh::connect( work, on[k], on[k + 1] );
			if ( !cut ) return false;
		}
		if ( !cut ) break;
	}
	if ( keep != 0 ) {
		// (a face on the side not kept goes; one on the plane goes when it faces the side not kept)
		for ( size_t f = 0; f < work.faces.size(); ++f ) if ( !work.faces[f].gone ) {
			bool off = false, flat = true;
			for ( const auto v : limen::polymesh::verticesOf( work, (int32_t) f ) ) {
				const float d = side( v ) * keep;
				if ( d < -eps ) off = true;
				if ( std::fabs( d ) > eps ) flat = false;
			}
			if ( flat ) off = limen::vector::dot( limen::polymesh::normal( work, (int32_t) f ), n ) * keep > 0;
			if ( off ) limen::polymesh::removeFace( work, (int32_t) f );
		}
		// (the opening along it closed: a face round each loop of open sides on it)
		if ( cap ) {
			limen::stl::vector<bool> seen( work.halves.size(), false );
			for ( size_t h = 0; h < work.halves.size(); ++h ) {
				if ( seen[h] || work.edges[edgeOf( (int32_t) h )].gone || work.halves[h].face >= 0 ) continue;
				limen::stl::vector<int32_t> loop;
				bool flat = true;
				int32_t at = (int32_t) h;
				do {
					seen[at] = true;
					loop.emplace_back( limen::polymesh::from( work, at ) );
					flat = flat && std::fabs( side( work.halves[at].vertex ) ) <= eps;
					at = work.halves[at].next;
				} while ( at != (int32_t) h && at >= 0 && loop.size() <= work.halves.size() );
				if ( !flat || loop.size() < 3 ) continue;
				const int32_t beside = work.halves[opposite( (int32_t) h )].face;
				if ( limen::polymesh::addFace( work, loop, beside >= 0 ? work.faces[beside].material : -1 ) < 0 ) return false;
			}
		}
	}
	mesh = std::move( work );
	return true;
}
bool limen::polymesh::inset( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, float amount, limen::stl::vector<int32_t>* added ) {
	limen::stl::vector<int32_t> list;
	for ( const auto face : faces ) {
		if ( !::liveFace( mesh, face ) ) return false;
		if ( std::find( list.begin(), list.end(), face ) == list.end() ) list.emplace_back( face );
	}
	if ( list.empty() ) return false;
	Mesh work = mesh;
	limen::stl::vector<int32_t> rings;
	for ( const auto face : list ) {
		const V3 normal = limen::polymesh::normal( work, face );
		if ( limen::vector::dot( normal, normal ) <= 0 ) return false;
		limen::stl::vector<int32_t> ring;
		if ( !limen::polymesh::extrude( work, { face }, { 0, 0, 0 }, &ring ) ) return false;
		// (each corner in along its two sides' inward normals, as far as puts both sides `amount` in: a mitre)
		const auto corners = limen::polymesh::verticesOf( work, face );
		const auto points = ::positionsOf( work, face );
		const size_t count = corners.size();
		for ( size_t i = 0; i < count; ++i ) {
			const V3& p = points[i];
			const V3 in = ::unit( limen::vector::cross( normal, p - points[( i + count - 1 ) % count] ) ), out = ::unit( limen::vector::cross( normal, points[( i + 1 ) % count] - p ) );
			const float c = 1.0f + limen::vector::dot( in, out );
			if ( c < 1.0e-4f ) return false; // (a corner turned back on itself)
			work.vertices[corners[i]].position = p + ( in + out ) * ( amount / c );
		}
		for ( const auto f : ring ) { work.faces[f].mapping = work.faces[face].mapping; rings.emplace_back( f ); } // (in its plane: its texture)
	}
	if ( added ) *added = rings;
	mesh = std::move( work );
	return true;
}
bool limen::polymesh::bevel( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& edges, float width, limen::stl::vector<int32_t>* added ) {
	if ( !( width > 0 ) ) return false;
	limen::stl::vector<int32_t> list, ends;
	for ( const auto edge : edges ) {
		if ( !::liveEdge( mesh, edge ) ) return false;
		if ( std::find( list.begin(), list.end(), edge ) != list.end() ) continue;
		list.emplace_back( edge );
		for ( const int32_t v : { mesh.halves[edge * 2 + 1].vertex, mesh.halves[edge * 2].vertex } ) {
			if ( std::find( ends.begin(), ends.end(), v ) != ends.end() ) return false; // (two chosen edges at it)
			ends.emplace_back( v );
			const auto out = limen::polymesh::outgoing( mesh, v );
			if ( out.size() != 3 ) return false;
			for ( const auto half : out ) if ( mesh.halves[half].face < 0 || mesh.halves[opposite( half )].face < 0 ) return false;
		}
	}
	if ( list.empty() ) return false;
	Mesh work = mesh;
	// (a vertex `width` from one toward another, along their edge; -1 when it is not that long)
	const auto along = [&]( int32_t v, int32_t toward ) -> int32_t {
		const V3 d = mesh.vertices[toward].position - mesh.vertices[v].position;
		const float l = ::length( d );
		if ( !( width < l ) ) return -1;
		const int32_t vertex = limen::polymesh::addVertex( work, mesh.vertices[v].position + d * ( width / l ) );
		work.vertices[vertex].paint = mesh.vertices[v].paint;
		return vertex;
	};
	struct Swap { int32_t face, vertex; limen::stl::vector<int32_t> with; };
	limen::stl::vector<Swap> swaps;
	limen::stl::vector<::Loop> chamfers;
	const auto& H = mesh.halves;
	for ( const auto edge : list ) {
		// (its half a to b in one face, b to a in the other; at a the third face has x2, a, x1 round it, at b y1, b, y2)
		const int32_t h = edge * 2, o = edge * 2 + 1;
		const int32_t f1 = H[h].face, f2 = H[o].face;
		if ( f1 == f2 ) return false;
		const int32_t a = H[o].vertex, b = H[h].vertex;
		const int32_t x1 = limen::polymesh::from( mesh, H[h].prev ), x2 = H[H[o].next].vertex, y1 = H[H[h].next].vertex, y2 = limen::polymesh::from( mesh, H[o].prev );
		const int32_t f3 = H[opposite( H[h].prev )].face, f4 = H[opposite( H[h].next )].face;
		if ( f3 != H[opposite( H[o].next )].face || f4 != H[opposite( H[o].prev )].face ) return false;
		const int32_t a1 = along( a, x1 ), a2 = along( a, x2 ), b1 = along( b, y1 ), b2 = along( b, y2 );
		if ( a1 < 0 || a2 < 0 || b1 < 0 || b2 < 0 ) return false;
		swaps.push_back( { f1, a, { a1 } } ); swaps.push_back( { f1, b, { b1 } } );
		swaps.push_back( { f2, a, { a2 } } ); swaps.push_back( { f2, b, { b2 } } );
		swaps.push_back( { f3, a, { a2, a1 } } ); swaps.push_back( { f4, b, { b1, b2 } } );
		::Loop chamfer = ::loopOf( mesh, f1, { a1, a2, b2, b1 }, false );
		chamfer.mapped = false;
		chamfers.emplace_back( std::move( chamfer ) );
	}
	limen::stl::vector<int32_t> out;
	for ( const auto& swap : swaps ) if ( std::find( out.begin(), out.end(), swap.face ) == out.end() ) out.emplace_back( swap.face );
	limen::stl::vector<::Loop> loops;
	for ( const auto face : out ) {
		limen::stl::vector<int32_t> corners;
		for ( const auto v : limen::polymesh::verticesOf( mesh, face ) ) {
			const auto it = std::find_if( swaps.begin(), swaps.end(), [&]( const Swap& s ) { return s.face == face && s.vertex == v; } );
			if ( it == swaps.end() ) corners.emplace_back( v ); else corners.insert( corners.end(), it->with.begin(), it->with.end() );
		}
		loops.emplace_back( ::loopOf( mesh, face, std::move( corners ) ) );
	}
	const size_t first = loops.size();
	loops.insert( loops.end(), chamfers.begin(), chamfers.end() );
	limen::stl::vector<int32_t> faced;
	if ( !::remake( work, out, loops, {}, &faced ) ) return false;
	// (a chamfer's texture the world's, as big as its face's)
	for ( size_t i = first; i < faced.size(); ++i ) {
		const auto scale = loops[i].mapping.scale;
		work.faces[faced[i]].mapping = limen::polymesh::mappingOf( limen::polymesh::normal( work, faced[i] ) );
		work.faces[faced[i]].mapping.scale = scale;
	}
	if ( added ) added->assign( faced.begin() + first, faced.end() );
	mesh = std::move( work );
	return true;
}
bool limen::polymesh::bridge( pod::PolyMesh& mesh, int32_t a, int32_t b, limen::stl::vector<int32_t>* added ) {
	if ( !::liveFace( mesh, a ) || !::liveFace( mesh, b ) || a == b ) return false;
	const auto A = limen::polymesh::verticesOf( mesh, a ), B = limen::polymesh::verticesOf( mesh, b );
	const size_t n = A.size();
	if ( B.size() != n ) return false;
	for ( const auto v : A ) if ( std::find( B.begin(), B.end(), v ) != B.end() ) return false;
	// (a's corner i with b's s - i: the other way round, as they face each other; the s nearest in all)
	size_t shift = 0;
	float least = INFINITY;
	for ( size_t s = 0; s < n; ++s ) {
		float sum = 0;
		for ( size_t i = 0; i < n; ++i ) { const V3 d = mesh.vertices[A[i]].position - mesh.vertices[B[( s + n - i ) % n]].position; sum += limen::vector::dot( d, d ); }
		if ( sum < least ) { least = sum; shift = s; }
	}
	limen::stl::vector<::Loop> loops;
	for ( size_t i = 0; i < n; ++i ) {
		::Loop side = ::loopOf( mesh, a, { A[i], A[( i + 1 ) % n], B[( shift + 2 * n - i - 1 ) % n], B[( shift + n - i ) % n] }, false );
		side.mapped = false;
		loops.emplace_back( std::move( side ) );
	}
	Mesh work = mesh;
	limen::stl::vector<int32_t> faced;
	if ( !::remake( work, { a, b }, loops, {}, &faced ) ) return false;
	for ( const auto f : faced ) work.faces[f].mapping.scale = mesh.faces[a].mapping.scale;
	if ( added ) *added = faced;
	mesh = std::move( work );
	return true;
}
bool limen::polymesh::thicken( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, float amount, limen::stl::vector<int32_t>* added ) {
	limen::stl::vector<int32_t> region;
	for ( const auto face : faces ) {
		if ( !::liveFace( mesh, face ) ) return false;
		if ( std::find( region.begin(), region.end(), face ) == region.end() ) region.emplace_back( face );
	}
	if ( region.empty() ) return false;
	const auto inRegion = [&]( int32_t face ) { return face >= 0 && std::find( region.begin(), region.end(), face ) != region.end(); };
	// (its rim: each edge of it open beyond it; one another face has is not a surface's)
	limen::stl::vector<int32_t> rim;
	for ( const auto face : region ) for ( const auto half : limen::polymesh::halvesOf( mesh, face ) ) {
		const int32_t other = mesh.halves[opposite( half )].face;
		if ( other < 0 ) rim.emplace_back( half ); else if ( !inRegion( other ) ) return false;
	}
	Mesh work = mesh;
	// (each corner behind it along the normals of its faces in it)
	limen::stl::vector<V3> normals( mesh.vertices.size(), V3{ 0, 0, 0 } );
	for ( const auto face : region ) { const V3 normal = limen::polymesh::normal( mesh, face ); for ( const auto v : limen::polymesh::verticesOf( mesh, face ) ) normals[v] = normals[v] + normal; }
	limen::stl::vector<int32_t> behind( mesh.vertices.size(), -1 );
	for ( size_t v = 0; v < normals.size(); ++v ) if ( limen::vector::dot( normals[v], normals[v] ) > 0 ) { behind[v] = limen::polymesh::addVertex( work, mesh.vertices[v].position - ::unit( normals[v] ) * amount ); work.vertices[behind[v]].paint = mesh.vertices[v].paint; }
	limen::stl::vector<::Loop> loops;
	for ( const auto face : region ) {
		auto corners = limen::polymesh::verticesOf( mesh, face );
		std::reverse( corners.begin(), corners.end() );
		for ( auto& v : corners ) v = behind[v];
		loops.emplace_back( ::loopOf( mesh, face, std::move( corners ), false ) );
	}
	const size_t walls = loops.size();
	for ( const auto half : rim ) {
		const int32_t x = limen::polymesh::from( mesh, half ), y = limen::polymesh::to( mesh, half );
		::Loop wall = ::loopOf( mesh, mesh.halves[half].face, { y, x, behind[x], behind[y] }, false );
		wall.mapped = false;
		loops.emplace_back( std::move( wall ) );
	}
	limen::stl::vector<int32_t> faced;
	if ( !::remake( work, {}, loops, {}, &faced ) ) return false;
	for ( size_t i = walls; i < faced.size(); ++i ) work.faces[faced[i]].mapping.scale = loops[i].mapping.scale;
	if ( added ) *added = faced;
	mesh = std::move( work );
	return true;
}
bool limen::polymesh::mirror( pod::PolyMesh& mesh, const pod::Vector3f& point, const pod::Vector3f& normal, bool keep ) {
	const V3 n = ::unit( normal );
	if ( limen::vector::dot( n, n ) <= 0 ) return false;
	const auto image = [&]( const V3& p ) { return p - n * ( 2.0f * limen::vector::dot( p - point, n ) ); };
	const auto turned = [&]( const V3& way ) { return way - n * ( 2.0f * limen::vector::dot( way, n ) ); };
	// (a texture mirrored: its axes, and its offset for the plane's distance from the origin)
	const auto mirrored = [&]( pod::PolyMesh::Mapping m ) {
		const float far = limen::vector::dot( point, n );
		m.offset.x += 2.0f * limen::vector::dot( m.u, n ) * far / ( m.scale.x != 0 ? m.scale.x : 1.0f );
		m.offset.y += 2.0f * limen::vector::dot( m.v, n ) * far / ( m.scale.y != 0 ? m.scale.y : 1.0f );
		m.u = turned( m.u ); m.v = turned( m.v );
		return m;
	};
	Mesh work = mesh;
	if ( !keep ) {
		for ( auto& v : work.vertices ) if ( !v.gone ) v.position = image( v.position );
		for ( auto& f : work.faces ) if ( !f.gone ) f.mapping = mirrored( f.mapping );
		limen::polymesh::flip( work );
		mesh = std::move( work );
		return true;
	}
	float extent = 1;
	for ( const auto& v : work.vertices ) if ( !v.gone ) extent = std::max( extent, ::length( v.position - point ) );
	const float eps = 1.0e-5f * extent;
	const auto on = [&]( int32_t v ) { return std::fabs( limen::vector::dot( work.vertices[v].position - point, n ) ) <= eps; };
	// (its faces on the plane go: they would be between it and its image)
	for ( size_t f = 0; f < work.faces.size(); ++f ) if ( !work.faces[f].gone ) {
		const auto corners = limen::polymesh::verticesOf( work, (int32_t) f );
		if ( std::all_of( corners.begin(), corners.end(), on ) ) limen::polymesh::removeFace( work, (int32_t) f );
	}
	limen::stl::vector<int32_t> images( work.vertices.size(), -1 );
	const size_t count = work.vertices.size();
	for ( size_t v = 0; v < count; ++v ) if ( !work.vertices[v].gone ) {
		images[v] = on( (int32_t) v ) ? (int32_t) v : limen::polymesh::addVertex( work, image( work.vertices[v].position ) );
		work.vertices[images[v]].paint = work.vertices[v].paint;
	}
	limen::stl::vector<::Loop> loops;
	for ( size_t f = 0; f < work.faces.size(); ++f ) if ( !work.faces[f].gone ) {
		auto corners = limen::polymesh::verticesOf( work, (int32_t) f );
		std::reverse( corners.begin(), corners.end() );
		for ( auto& v : corners ) v = images[v];
		::Loop loop = ::loopOf( work, (int32_t) f, std::move( corners ), false );
		loop.mapping = mirrored( loop.mapping );
		loops.emplace_back( std::move( loop ) );
	}
	if ( !::remake( work, {}, loops ) ) return false;
	mesh = std::move( work );
	return true;
}
// a boolean: each solid's faces cut by a BSP tree of the other's (Thibault and Naylor's; as csg.js puts it together), the pieces joined into one mesh again
namespace {
	struct Piece { limen::stl::vector<V3> points; V3 normal = {}; float w = 0; int32_t material = -1; pod::PolyMesh::Mapping mapping; };
	struct Node {
		bool planed = false;
		V3 normal = {}; float w = 0;
		std::unique_ptr<Node> front, back;
		limen::stl::vector<Piece> pieces;
	};
	const float SPLIT_EPS = 1.0e-5f;
	// (a piece by the plane: on it, to the side its face faces or the other; across it, cut in two)
	void splitPiece( const V3& n, float w, const Piece& p, limen::stl::vector<Piece>& onFront, limen::stl::vector<Piece>& onBack, limen::stl::vector<Piece>& front, limen::stl::vector<Piece>& back ) {
		enum { ON = 0, FRONT = 1, BACK = 2, ACROSS = 3 };
		int all = 0;
		limen::stl::vector<int> types( p.points.size() );
		for ( size_t i = 0; i < p.points.size(); ++i ) {
			const float t = limen::vector::dot( n, p.points[i] ) - w;
			types[i] = t < -SPLIT_EPS ? BACK : t > SPLIT_EPS ? FRONT : ON;
			all |= types[i];
		}
		if ( all == ON ) { ( limen::vector::dot( n, p.normal ) > 0 ? onFront : onBack ).emplace_back( p ); return; }
		if ( all == FRONT ) { front.emplace_back( p ); return; }
		if ( all == BACK ) { back.emplace_back( p ); return; }
		Piece f = p, b = p;
		f.points.clear(); b.points.clear();
		for ( size_t i = 0, count = p.points.size(); i < count; ++i ) {
			const size_t j = ( i + 1 ) % count;
			const int ti = types[i], tj = types[j];
			const V3& vi = p.points[i];
			const V3& vj = p.points[j];
			if ( ti != BACK ) f.points.emplace_back( vi );
			if ( ti != FRONT ) b.points.emplace_back( vi );
			if ( ( ti | tj ) == ACROSS ) {
				const float t = ( w - limen::vector::dot( n, vi ) ) / limen::vector::dot( n, vj - vi );
				const V3 v = vi + ( vj - vi ) * t;
				f.points.emplace_back( v );
				b.points.emplace_back( v );
			}
		}
		if ( f.points.size() >= 3 ) front.emplace_back( std::move( f ) );
		if ( b.points.size() >= 3 ) back.emplace_back( std::move( b ) );
	}
	void invert( Node& node ) {
		for ( auto& p : node.pieces ) { std::reverse( p.points.begin(), p.points.end() ); p.normal = p.normal * -1.0f; p.w = -p.w; }
		node.normal = node.normal * -1.0f; node.w = -node.w;
		if ( node.front ) invert( *node.front );
		if ( node.back ) invert( *node.back );
		std::swap( node.front, node.back );
	}
	// (what of the pieces is outside the node's solid)
	limen::stl::vector<Piece> clipPieces( const Node& node, const limen::stl::vector<Piece>& pieces ) {
		if ( !node.planed ) return pieces;
		limen::stl::vector<Piece> front, back;
		for ( const auto& p : pieces ) splitPiece( node.normal, node.w, p, front, back, front, back );
		if ( node.front ) front = clipPieces( *node.front, front );
		if ( node.back ) back = clipPieces( *node.back, back ); else back.clear();
		front.insert( front.end(), back.begin(), back.end() );
		return front;
	}
	void clipTo( Node& node, const Node& other ) {
		node.pieces = clipPieces( other, node.pieces );
		if ( node.front ) clipTo( *node.front, other );
		if ( node.back ) clipTo( *node.back, other );
	}
	void allPieces( const Node& node, limen::stl::vector<Piece>& out ) {
		out.insert( out.end(), node.pieces.begin(), node.pieces.end() );
		if ( node.front ) allPieces( *node.front, out );
		if ( node.back ) allPieces( *node.back, out );
	}
	void build( Node& node, const limen::stl::vector<Piece>& pieces ) {
		if ( pieces.empty() ) return;
		if ( !node.planed ) { node.planed = true; node.normal = pieces[0].normal; node.w = pieces[0].w; }
		limen::stl::vector<Piece> front, back;
		for ( const auto& p : pieces ) splitPiece( node.normal, node.w, p, node.pieces, node.pieces, front, back );
		if ( !front.empty() ) { if ( !node.front ) node.front = std::make_unique<Node>(); build( *node.front, front ); }
		if ( !back.empty() ) { if ( !node.back ) node.back = std::make_unique<Node>(); build( *node.back, back ); }
	}
	limen::stl::vector<Piece> piecesOf( const Mesh& mesh, const limen::stl::vector<limen::stl::string>& materials ) {
		limen::stl::vector<Piece> pieces;
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
			Piece p;
			p.points = ::positionsOf( mesh, (int32_t) f );
			p.normal = limen::polymesh::normal( mesh, (int32_t) f );
			if ( limen::vector::dot( p.normal, p.normal ) <= 0 ) continue;
			p.w = limen::vector::dot( p.normal, p.points[0] );
			const int32_t m = mesh.faces[f].material;
			p.material = m >= 0 && (size_t) m < mesh.materials.size() ? (int32_t) ( std::find( materials.begin(), materials.end(), mesh.materials[m] ) - materials.begin() ) : -1;
			p.mapping = mesh.faces[f].mapping;
			pieces.emplace_back( std::move( p ) );
		}
		return pieces;
	}
	bool sameMapping( const pod::PolyMesh::Mapping& a, const pod::PolyMesh::Mapping& b ) {
		const auto close = []( float x, float y ) { return std::fabs( x - y ) <= 1.0e-4f; };
		return close( a.u.x, b.u.x ) && close( a.u.y, b.u.y ) && close( a.u.z, b.u.z ) && close( a.v.x, b.v.x ) && close( a.v.y, b.v.y ) && close( a.v.z, b.v.z )
			&& close( a.offset.x, b.offset.x ) && close( a.offset.y, b.offset.y ) && close( a.scale.x, b.scale.x ) && close( a.scale.y, b.scale.y );
	}
	// (a vertex of two edges along a line: taken out of its faces)
	bool straighten( Mesh& work, float eps ) {
		for ( size_t v = 0; v < work.vertices.size(); ++v ) {
			if ( work.vertices[v].gone || work.vertices[v].edge < 0 ) continue;
			const auto out = limen::polymesh::outgoing( work, (int32_t) v );
			if ( out.size() != 2 ) continue;
			const V3& p = work.vertices[v].position;
			const V3 a = work.vertices[work.halves[out[0]].vertex].position - p, b = work.vertices[work.halves[out[1]].vertex].position - p;
			if ( ::length( limen::vector::cross( a, b ) ) > eps * ( ::length( a ) + ::length( b ) ) || limen::vector::dot( a, b ) >= 0 ) continue;
			limen::stl::vector<int32_t> faces;
			limen::stl::vector<::Loop> loops;
			for ( const auto half : out ) for ( const int32_t f : { work.halves[half].face, work.halves[opposite( half )].face } ) {
				if ( f < 0 || std::find( faces.begin(), faces.end(), f ) != faces.end() ) continue;
				faces.emplace_back( f );
				auto corners = limen::polymesh::verticesOf( work, f );
				corners.erase( std::remove( corners.begin(), corners.end(), (int32_t) v ), corners.end() );
				if ( corners.size() < 3 ) { faces.clear(); break; }
				loops.emplace_back( ::loopOf( work, f, std::move( corners ) ) );
			}
			if ( faces.empty() ) continue;
			Mesh trial = work;
			if ( ::remake( trial, faces, loops ) ) { work = std::move( trial ); return true; }
		}
		return false;
	}
}
bool limen::polymesh::boolean( pod::PolyMesh& mesh, const pod::PolyMesh& other, int op ) {
	if ( op < UNION || op > INTERSECT ) return false;
	limen::stl::vector<limen::stl::string> materials = mesh.materials;
	for ( const auto& m : other.materials ) if ( std::find( materials.begin(), materials.end(), m ) == materials.end() ) materials.emplace_back( m );
	Node a, b;
	build( a, ::piecesOf( mesh, materials ) );
	build( b, ::piecesOf( other, materials ) );
	if ( op == SUBTRACT || op == INTERSECT ) invert( a );
	if ( op == INTERSECT ) {
		clipTo( b, a ); invert( b ); clipTo( a, b ); clipTo( b, a );
	} else {
		clipTo( a, b ); clipTo( b, a ); invert( b ); clipTo( b, a ); invert( b );
	}
	limen::stl::vector<Piece> theirs;
	allPieces( b, theirs );
	build( a, theirs );
	if ( op == SUBTRACT || op == INTERSECT ) invert( a );
	limen::stl::vector<Piece> pieces;
	allPieces( a, pieces );

	// (one mesh again: their corners as one where they are as near as can be told apart, each piece's sides given the corners of others that lie along them)
	float extent = 1;
	for ( const auto& p : pieces ) for ( const auto& q : p.points ) extent = std::max( { extent, std::fabs( q.x ), std::fabs( q.y ), std::fabs( q.z ) } );
	const float eps = 1.0e-4f * extent;
	Mesh work;
	work.materials = materials;
	work.smoothing = mesh.smoothing;
	const auto weld = [&]( const V3& p ) {
		for ( size_t i = 0; i < work.vertices.size(); ++i ) { const V3 d = work.vertices[i].position - p; if ( std::fabs( d.x ) <= eps && std::fabs( d.y ) <= eps && std::fabs( d.z ) <= eps ) return (int32_t) i; }
		return limen::polymesh::addVertex( work, p );
	};
	limen::stl::vector<limen::stl::vector<int32_t>> loops;
	for ( const auto& p : pieces ) {
		limen::stl::vector<int32_t> loop;
		for ( const auto& q : p.points ) { const int32_t v = weld( q ); if ( loop.empty() || loop.back() != v ) loop.emplace_back( v ); }
		while ( loop.size() > 1 && loop.back() == loop.front() ) loop.pop_back();
		loops.emplace_back( std::move( loop ) );
	}
	for ( auto& loop : loops ) {
		limen::stl::vector<int32_t> full;
		for ( size_t i = 0; i < loop.size(); ++i ) {
			const V3& a = work.vertices[loop[i]].position;
			const V3 ab = work.vertices[loop[( i + 1 ) % loop.size()]].position - a;
			const float span = limen::vector::dot( ab, ab );
			full.emplace_back( loop[i] );
			if ( span <= 0 ) continue;
			limen::stl::vector<std::pair<float, int32_t>> along;
			for ( size_t v = 0; v < work.vertices.size(); ++v ) {
				if ( (int32_t) v == loop[i] || (int32_t) v == loop[( i + 1 ) % loop.size()] ) continue;
				const V3 ap = work.vertices[v].position - a;
				const float t = limen::vector::dot( ap, ab ) / span;
				if ( t <= 0 || t >= 1 ) continue;
				const V3 off = ap - ab * t;
				if ( limen::vector::dot( off, off ) <= eps * eps ) along.push_back( { t, (int32_t) v } );
			}
			std::sort( along.begin(), along.end() );
			for ( const auto& [ t, v ] : along ) full.emplace_back( v );
		}
		loop = std::move( full );
	}
	for ( size_t i = 0; i < pieces.size(); ++i ) {
		if ( loops[i].size() < 3 ) continue;
		limen::stl::vector<V3> points;
		for ( const auto v : loops[i] ) points.emplace_back( work.vertices[v].position );
		if ( ::length( ::newell( points ) ) <= eps * eps ) continue; // (no area)
		const int32_t face = limen::polymesh::addFace( work, loops[i], pieces[i].material );
		if ( face < 0 ) return false;
		work.faces[face].mapping = pieces[i].mapping;
	}
	limen::polymesh::joinFlat( work );
	mesh = std::move( work );
	return true;
}
void limen::polymesh::joinFlat( pod::PolyMesh& mesh ) {
	for ( size_t guard = 0; guard < mesh.edges.size() * 4 + 16; ++guard ) {
		if ( ::straighten( mesh, 1.0e-4f ) ) continue;
		bool joined = false;
		for ( size_t e = 0; e < mesh.edges.size() && !joined; ++e ) if ( !mesh.edges[e].gone ) {
			const int32_t f = mesh.halves[e * 2].face, g = mesh.halves[e * 2 + 1].face;
			if ( f < 0 || g < 0 || f == g || mesh.faces[f].material != mesh.faces[g].material || !::sameMapping( mesh.faces[f].mapping, mesh.faces[g].mapping ) ) continue;
			const V3 nf = limen::polymesh::normal( mesh, f ), ng = limen::polymesh::normal( mesh, g );
			if ( limen::vector::dot( nf, ng ) < 1.0f - 1.0e-5f ) continue;
			joined = limen::polymesh::combine( mesh, f, g );
		}
		if ( !joined ) break;
	}
	limen::polymesh::compact( mesh );
}
size_t limen::polymesh::fromTriangles( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& positions, const limen::stl::vector<pod::Vector2f>& uvs, const limen::stl::vector<int32_t>& materials ) {
	const size_t count = positions.size() / 3;
	float extent = 1;
	for ( const auto& p : positions ) extent = std::max( { extent, std::fabs( p.x ), std::fabs( p.y ), std::fabs( p.z ) } );
	const float cell = 1.0e-5f * extent;
	// (a corner one with any as near: by its cell of a grid that fine)
	limen::stl::unordered_map<uint64_t, int32_t> welded;
	const auto weld = [&]( const V3& p ) {
		const auto at = [&]( float x ) { return (uint64_t) ( (int64_t) std::llround( x / cell ) & 0x1FFFFF ); };
		const uint64_t key = at( p.x ) | ( at( p.y ) << 21 ) | ( at( p.z ) << 42 );
		auto it = welded.find( key );
		if ( it != welded.end() ) return it->second;
		const int32_t v = limen::polymesh::addVertex( mesh, p );
		welded.emplace( key, v );
		return v;
	};
	size_t skipped = 0;
	for ( size_t t = 0; t < count; ++t ) {
		const V3 &p0 = positions[t * 3], &p1 = positions[t * 3 + 1], &p2 = positions[t * 3 + 2];
		const int32_t a = weld( p0 ), b = weld( p1 ), c = weld( p2 );
		const V3 e1 = p1 - p0, e2 = p2 - p0;
		const float d11 = limen::vector::dot( e1, e1 ), d12 = limen::vector::dot( e1, e2 ), d22 = limen::vector::dot( e2, e2 ), det = d11 * d22 - d12 * d12;
		if ( a == b || b == c || a == c || !( det > 1.0e-12f * ( d11 * d22 + 1.0e-30f ) ) ) { ++skipped; continue; }
		const int32_t face = limen::polymesh::addFace( mesh, { a, b, c }, t < materials.size() ? materials[t] : -1 );
		if ( face < 0 ) { ++skipped; continue; }
		// (its mapping: u and v the ways in its plane whose dots with its corners give their coordinates, each a unit way over how far a repeat is)
		if ( t * 3 + 2 < uvs.size() ) {
			const auto& uv0 = uvs[t * 3]; const auto& uv1 = uvs[t * 3 + 1]; const auto& uv2 = uvs[t * 3 + 2];
			const auto axis = [&]( float d1, float d2 ) { return e1 * ( ( d1 * d22 - d2 * d12 ) / det ) + e2 * ( ( d2 * d11 - d1 * d12 ) / det ); };
			const V3 u = axis( uv1.x - uv0.x, uv2.x - uv0.x ), v = axis( uv1.y - uv0.y, uv2.y - uv0.y );
			const float lu = ::length( u ), lv = ::length( v );
			if ( lu > 1.0e-12f && lv > 1.0e-12f ) {
				auto& m = mesh.faces[face].mapping;
				m.u = u * ( 1.0f / lu ); m.v = v * ( 1.0f / lv );
				m.scale = { 1.0f / lu, 1.0f / lv };
				m.offset = { uv0.x - limen::vector::dot( p0, u ), uv0.y - limen::vector::dot( p0, v ) };
			}
		}
	}
	limen::polymesh::joinFlat( mesh );
	return skipped;
}
bool limen::polymesh::quadSlice( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, uint32_t u, uint32_t v, limen::stl::vector<int32_t>* pieces ) {
	if ( u < 1 || v < 1 ) return false;
	limen::stl::vector<int32_t> list;
	for ( const auto face : faces ) {
		if ( !::liveFace( mesh, face ) || limen::polymesh::halvesOf( mesh, face ).size() != 4 ) return false;
		if ( std::find( list.begin(), list.end(), face ) == list.end() ) list.emplace_back( face );
	}
	if ( list.empty() ) return false;
	Mesh work = mesh;
	const size_t before = work.faces.size();
	// (the vertices from a to b along their edge, cut into `parts`)
	const auto chain = [&]( int32_t a, int32_t b, uint32_t parts, limen::stl::vector<int32_t>& out ) {
		out = { a };
		int32_t at = a;
		for ( uint32_t k = 1; k < parts; ++k ) {
			const int32_t half = limen::polymesh::find( work, at, b );
			if ( half < 0 ) return false;
			const int32_t edge = edgeOf( half );
			const float t = 1.0f / ( parts - k + 1 );
			const int32_t cut = limen::polymesh::split( work, edge, work.halves[edge * 2 + 1].vertex == at ? t : 1.0f - t ); // (split's t is from its edge's start)
			if ( cut < 0 ) return false;
			out.emplace_back( cut );
			at = cut;
		}
		out.emplace_back( b );
		return true;
	};
	for ( const auto face : list ) {
		const auto c = limen::polymesh::verticesOf( work, face );
		if ( c.size() != 4 ) return false;
		// (its first edge and the one across it cut u ways and joined, each of those rungs cut v ways and joined across)
		limen::stl::vector<int32_t> p, q;
		if ( !chain( c[0], c[1], u, p ) || !chain( c[3], c[2], u, q ) ) return false;
		for ( uint32_t k = 1; k < u; ++k ) if ( !limen::polymesh::connect( work, p[k], q[k] ) ) return false;
		limen::stl::vector<limen::stl::vector<int32_t>> rungs( u + 1 );
		for ( uint32_t k = 0; k <= u; ++k ) if ( !chain( p[k], q[k], v, rungs[k] ) ) return false;
		for ( uint32_t k = 0; k < u; ++k ) for ( uint32_t j = 1; j < v; ++j ) if ( !limen::polymesh::connect( work, rungs[k][j], rungs[k + 1][j] ) ) return false;
	}
	if ( pieces ) {
		*pieces = list;
		for ( size_t f = before; f < work.faces.size(); ++f ) if ( !work.faces[f].gone ) pieces->emplace_back( (int32_t) f );
	}
	mesh = std::move( work );
	return true;
}

bool limen::polymesh::combine( pod::PolyMesh& mesh, int32_t a, int32_t b ) {
	if ( !::liveFace( mesh, a ) || !::liveFace( mesh, b ) || a == b ) return false;
	const auto H = limen::polymesh::halvesOf( mesh, a );
	const size_t n = H.size();
	limen::stl::vector<bool> shared( n );
	size_t count = 0;
	for ( size_t i = 0; i < n; ++i ) if ( ( shared[i] = mesh.halves[opposite( H[i] )].face == b ) ) ++count;
	if ( !count || count == n ) return false;
	// (one run of them round it, from P to Q; inside it, vertices of no other edge)
	size_t start = n, runs = 0;
	for ( size_t i = 0; i < n; ++i ) if ( shared[i] && !shared[( i + n - 1 ) % n] ) { start = i; ++runs; }
	if ( runs != 1 ) return false;
	for ( size_t j = 0; j + 1 < count; ++j ) if ( limen::polymesh::outgoing( mesh, mesh.halves[H[( start + j ) % n]].vertex ).size() != 2 ) return false;
	const int32_t P = limen::polymesh::from( mesh, H[start] ), Q = mesh.halves[H[( start + count - 1 ) % n]].vertex;
	// (its corners from Q round to P, then the other's from P round to Q, less P)
	limen::stl::vector<int32_t> corners;
	for ( size_t m = 0; m < n - count; ++m ) corners.emplace_back( limen::polymesh::from( mesh, H[( start + count + m ) % n] ) );
	corners.emplace_back( P );
	int32_t at = mesh.halves[opposite( H[start] )].next;
	for ( size_t guard = 0; limen::polymesh::from( mesh, at ) != Q && guard <= mesh.halves.size(); ++guard ) {
		if ( limen::polymesh::from( mesh, at ) != P ) corners.emplace_back( limen::polymesh::from( mesh, at ) );
		at = mesh.halves[at].next;
	}
	Mesh work = mesh;
	if ( !::remake( work, { a, b }, { ::loopOf( mesh, a, std::move( corners ) ) } ) ) return false;
	mesh = std::move( work );
	return true;
}
limen::stl::vector<int32_t> limen::polymesh::loop( const pod::PolyMesh& mesh, int32_t edge ) {
	limen::stl::vector<int32_t> edges;
	if ( !::liveEdge( mesh, edge ) ) return edges;
	// (a vertex four edges meet at, each between two faces: the way on is the edge across from the one it came by)
	const auto four = [&]( int32_t vertex ) {
		const auto out = limen::polymesh::outgoing( mesh, vertex );
		if ( out.size() != 4 ) return false;
		for ( const auto half : out ) if ( mesh.halves[half].face < 0 || mesh.halves[opposite( half )].face < 0 ) return false;
		return true;
	};
	limen::stl::vector<bool> seen( mesh.edges.size(), false );
	seen[edge] = true;
	// (on from a half through the vertex it goes to: true when it comes round to where it began)
	const auto walk = [&]( int32_t half, limen::stl::vector<int32_t>& out ) {
		while ( four( mesh.halves[half].vertex ) ) {
			half = mesh.halves[opposite( mesh.halves[half].next )].next;
			if ( edgeOf( half ) == edge ) return true;
			if ( seen[edgeOf( half )] ) return false;
			seen[edgeOf( half )] = true;
			out.emplace_back( edgeOf( half ) );
		}
		return false;
	};
	limen::stl::vector<int32_t> ahead, behind;
	if ( !walk( edge * 2, ahead ) ) walk( edge * 2 + 1, behind );
	edges.assign( behind.rbegin(), behind.rend() );
	edges.emplace_back( edge );
	edges.insert( edges.end(), ahead.begin(), ahead.end() );
	return edges;
}
limen::stl::vector<int32_t> limen::polymesh::ring( const pod::PolyMesh& mesh, int32_t edge ) {
	limen::stl::vector<int32_t> edges;
	if ( !::liveEdge( mesh, edge ) ) return edges;
	limen::stl::vector<bool> seen( mesh.edges.size(), false );
	seen[edge] = true;
	// (across a four-sided face from a half of it, and on into the face beyond)
	const auto walk = [&]( int32_t half, limen::stl::vector<int32_t>& out ) {
		for ( int32_t face; ( face = mesh.halves[half].face ) >= 0 && limen::polymesh::halvesOf( mesh, face ).size() == 4; ) {
			half = mesh.halves[mesh.halves[half].next].next;
			if ( edgeOf( half ) == edge ) return true;
			if ( seen[edgeOf( half )] ) return false;
			seen[edgeOf( half )] = true;
			out.emplace_back( edgeOf( half ) );
			half = opposite( half );
		}
		return false;
	};
	limen::stl::vector<int32_t> ahead, behind;
	if ( !walk( edge * 2, ahead ) ) walk( edge * 2 + 1, behind );
	edges.assign( behind.rbegin(), behind.rend() );
	edges.emplace_back( edge );
	edges.insert( edges.end(), ahead.begin(), ahead.end() );
	return edges;
}
limen::stl::vector<int32_t> limen::polymesh::grow( const pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces ) {
	limen::stl::vector<bool> in( mesh.faces.size(), false );
	for ( const auto face : faces ) if ( ::liveFace( mesh, face ) ) {
		in[face] = true;
		for ( const auto half : limen::polymesh::halvesOf( mesh, face ) ) if ( mesh.halves[opposite( half )].face >= 0 ) in[mesh.halves[opposite( half )].face] = true;
	}
	limen::stl::vector<int32_t> out;
	for ( size_t f = 0; f < in.size(); ++f ) if ( in[f] ) out.emplace_back( (int32_t) f );
	return out;
}
limen::stl::vector<int32_t> limen::polymesh::shrink( const pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces ) {
	limen::stl::vector<bool> in( mesh.faces.size(), false );
	for ( const auto face : faces ) if ( ::liveFace( mesh, face ) ) in[face] = true;
	limen::stl::vector<int32_t> out;
	for ( size_t f = 0; f < in.size(); ++f ) if ( in[f] ) {
		bool border = false;
		for ( const auto half : limen::polymesh::halvesOf( mesh, (int32_t) f ) ) {
			const int32_t other = mesh.halves[opposite( half )].face;
			if ( other >= 0 && !in[other] ) { border = true; break; }
		}
		if ( !border ) out.emplace_back( (int32_t) f );
	}
	return out;
}

limen::stl::vector<int32_t> limen::polymesh::prism( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& outline, const pod::Vector3f& extent, int32_t material ) {
	limen::stl::vector<int32_t> faces;
	const size_t n = outline.size();
	if ( n < 3 ) return faces;
	const bool reversed = limen::vector::dot( ::newell( outline ), extent ) < 0; // (counter-clockwise seen from where it is swept to)
	limen::stl::vector<int32_t> bottom( n ), top( n );
	for ( size_t i = 0; i < n; ++i ) {
		const auto& p = outline[reversed ? n - 1 - i : i];
		bottom[i] = limen::polymesh::addVertex( mesh, p );
		top[i] = limen::polymesh::addVertex( mesh, p + extent );
	}
	faces.emplace_back( limen::polymesh::addFace( mesh, limen::stl::vector<int32_t>( bottom.rbegin(), bottom.rend() ), material ) );
	faces.emplace_back( limen::polymesh::addFace( mesh, top, material ) );
	for ( size_t i = 0; i < n; ++i ) {
		const size_t j = ( i + 1 ) % n;
		faces.emplace_back( limen::polymesh::addFace( mesh, { bottom[i], bottom[j], top[j], top[i] }, material ) );
	}
	return faces;
}
limen::stl::vector<int32_t> limen::polymesh::box( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material ) {
	return limen::polymesh::prism( mesh, { { min.x, min.y, max.z }, { max.x, min.y, max.z }, { max.x, min.y, min.z }, { min.x, min.y, min.z } }, { 0, max.y - min.y, 0 }, material );
}
limen::stl::vector<int32_t> limen::polymesh::cylinder( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t sides, int32_t material ) {
	sides = std::max<uint32_t>( 3, sides );
	const float cx = ( min.x + max.x ) * 0.5f, cz = ( min.z + max.z ) * 0.5f, rx = ( max.x - min.x ) * 0.5f, rz = ( max.z - min.z ) * 0.5f;
	limen::stl::vector<pod::Vector3f> outline;
	for ( uint32_t i = 0; i < sides; ++i ) {
		const float a = 6.28318531f * i / sides;
		outline.push_back( { cx + rx * std::cos( a ), min.y, cz + rz * std::sin( a ) } );
	}
	return limen::polymesh::prism( mesh, outline, { 0, max.y - min.y, 0 }, material );
}
limen::stl::vector<int32_t> limen::polymesh::wedge( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material ) {
	return limen::polymesh::prism( mesh, { { min.x, min.y, max.z }, { min.x, min.y, min.z }, { min.x, max.y, min.z } }, { max.x - min.x, 0, 0 }, material );
}
limen::stl::vector<int32_t> limen::polymesh::stairs( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t steps, int32_t material ) {
	steps = std::max<uint32_t>( 1, steps );
	const float height = max.y - min.y, depth = max.z - min.z;
	const auto rise = [&]( uint32_t k ) { return min.y + height * ( k + 1 ) / steps; }; // (step k's top: k = 0 the lowest, at +z)
	const auto front = [&]( uint32_t k ) { return max.z - depth * k / steps; };
	// (its side: along the bottom, up the back, then each step's tread and riser down to the front)
	limen::stl::vector<pod::Vector3f> outline = { { min.x, min.y, max.z }, { min.x, min.y, min.z }, { min.x, max.y, min.z } };
	for ( uint32_t k = steps; k-- > 0; ) {
		outline.push_back( { min.x, rise( k ), front( k ) } );
		if ( k > 0 ) outline.push_back( { min.x, rise( k - 1 ), front( k ) } );
	}
	return limen::polymesh::prism( mesh, outline, { max.x - min.x, 0, 0 }, material );
}

limen::stl::vector<int32_t> limen::polymesh::walls( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& path, bool closed, float thickness, float height, int32_t material ) {
	limen::stl::vector<int32_t> faces;
	const size_t n = path.size();
	if ( n < 2 || ( closed && n < 3 ) || !( thickness > 0 ) || height == 0 ) return faces;
	const size_t segments = closed ? n : n - 1;
	// (each segment's side: across it on the ground; a point's offset the mitre of the sides of the segments either side of it, no more than 4 times as far)
	const auto sideOf = [&]( size_t i ) { const V3 d = path[( i + 1 ) % n] - path[i]; return ::unit( V3{ -d.z, 0, d.x } ); };
	limen::stl::vector<int32_t> lb( n ), rb( n ), lt( n ), rt( n );
	for ( size_t i = 0; i < n; ++i ) {
		const bool first = !closed && i == 0, last = !closed && i == n - 1;
		const V3 before = first ? sideOf( 0 ) : sideOf( ( i + segments - 1 ) % segments ), after = last ? sideOf( n - 2 ) : sideOf( i % segments );
		V3 mitre = ::unit( before + after );
		const float c = limen::vector::dot( mitre, after );
		if ( limen::vector::dot( mitre, mitre ) <= 0 || c < 0.25f ) mitre = after * 4.0f; else mitre = mitre * ( 1.0f / c );
		const V3 off = mitre * ( thickness * 0.5f ), up = { 0, height, 0 };
		lb[i] = limen::polymesh::addVertex( mesh, path[i] + off ); rb[i] = limen::polymesh::addVertex( mesh, path[i] - off );
		lt[i] = limen::polymesh::addVertex( mesh, path[i] + off + up ); rt[i] = limen::polymesh::addVertex( mesh, path[i] - off + up );
	}
	// (a face turned to face the way it should: its corners the other way round if not)
	const auto face = [&]( limen::stl::vector<int32_t> loop, const V3& way ) {
		limen::stl::vector<V3> points;
		for ( const auto v : loop ) points.emplace_back( mesh.vertices[v].position );
		if ( limen::vector::dot( ::newell( points ), way ) < 0 ) std::reverse( loop.begin(), loop.end() );
		faces.emplace_back( limen::polymesh::addFace( mesh, loop, material ) );
	};
	const V3 up = { 0, height > 0 ? 1.0f : -1.0f, 0 };
	for ( size_t i = 0; i < segments; ++i ) {
		const size_t j = ( i + 1 ) % n;
		const V3 side = sideOf( i );
		face( { lt[i], lt[j], rt[j], rt[i] }, up );
		face( { lb[i], lb[j], rb[j], rb[i] }, up * -1.0f );
		face( { lb[i], lb[j], lt[j], lt[i] }, side );
		face( { rb[i], rb[j], rt[j], rt[i] }, side * -1.0f );
	}
	if ( !closed ) {
		face( { lb[0], rb[0], rt[0], lt[0] }, path[0] - path[1] );
		face( { lb[n - 1], rb[n - 1], rt[n - 1], lt[n - 1] }, path[n - 1] - path[n - 2] );
	}
	return faces;
}
pod::Vector3f limen::polymesh::normal( const pod::PolyMesh& mesh, int32_t face ) { return ::unit( ::newell( ::positionsOf( mesh, face ) ) ); }
pod::Vector3f limen::polymesh::center( const pod::PolyMesh& mesh, int32_t face ) {
	const auto points = ::positionsOf( mesh, face );
	V3 sum = { 0, 0, 0 };
	for ( const auto& p : points ) sum = sum + p;
	return points.empty() ? sum : sum * ( 1.0f / points.size() );
}
float limen::polymesh::area( const pod::PolyMesh& mesh, int32_t face ) { return 0.5f * ::length( ::newell( ::positionsOf( mesh, face ) ) ); }
bool limen::polymesh::smooth( const pod::PolyMesh& mesh, int32_t half ) {
	const auto& edge = mesh.edges[edgeOf( half )];
	const int32_t a = mesh.halves[half].face, b = mesh.halves[opposite( half )].face;
	if ( a < 0 || b < 0 || a == b || edge.smooth == pod::PolyMesh::HARD ) return false;
	if ( edge.smooth == pod::PolyMesh::SOFT ) return true;
	if ( mesh.smoothing <= 0 ) return false;
	return limen::vector::dot( limen::polymesh::normal( mesh, a ), limen::polymesh::normal( mesh, b ) ) > std::cos( mesh.smoothing * 3.14159265f / 180.0f );
}
pod::PolyMesh::Mapping limen::polymesh::mappingOf( const pod::Vector3f& n ) {
	pod::PolyMesh::Mapping mapping;
	const float x = std::fabs( n.x ), y = std::fabs( n.y ), z = std::fabs( n.z );
	if ( y >= x && y >= z ) { mapping.u = { 1, 0, 0 }; mapping.v = { 0, 0, 1 }; } // (a floor or a ceiling: v to +z, its top to -z)
	else if ( x >= z ) { mapping.u = { 0, 0, -1 }; mapping.v = { 0, -1, 0 }; }
	else { mapping.u = { 1, 0, 0 }; mapping.v = { 0, -1, 0 }; }
	return mapping;
}
pod::Vector2f limen::polymesh::uvOf( const pod::PolyMesh::Mapping& mapping, const pod::Vector3f& p ) {
	return {
		limen::vector::dot( p, mapping.u ) / ( mapping.scale.x != 0 ? mapping.scale.x : 1.0f ) + mapping.offset.x,
		limen::vector::dot( p, mapping.v ) / ( mapping.scale.y != 0 ? mapping.scale.y : 1.0f ) + mapping.offset.y,
	};
}

namespace {
	// (a way turned about a unit axis: Rodrigues')
	V3 rotated( const V3& x, const V3& axis, float angle ) {
		const float c = std::cos( angle ), s = std::sin( angle );
		return x * c + limen::vector::cross( axis, x ) * s + axis * ( limen::vector::dot( axis, x ) * ( 1.0f - c ) );
	}
}
bool limen::polymesh::justify( pod::PolyMesh& mesh, int32_t face, int how ) {
	if ( !::liveFace( mesh, face ) || how < FIT || how > CENTER ) return false;
	auto& m = mesh.faces[face].mapping;
	const auto points = ::positionsOf( mesh, face );
	// (the texture over it: its corners' coordinates' extent)
	const auto extent = [&]( V2& lo, V2& hi ) {
		lo = { INFINITY, INFINITY }; hi = { -INFINITY, -INFINITY };
		for ( const auto& p : points ) { const auto uv = limen::polymesh::uvOf( m, p ); lo = { std::min( lo.x, uv.x ), std::min( lo.y, uv.y ) }; hi = { std::max( hi.x, uv.x ), std::max( hi.y, uv.y ) }; }
	};
	V2 lo, hi;
	extent( lo, hi );
	switch ( how ) {
		case FIT: {
			if ( !( hi.x - lo.x > 1.0e-6f && hi.y - lo.y > 1.0e-6f ) ) return false;
			m.scale = { m.scale.x * ( hi.x - lo.x ), m.scale.y * ( hi.y - lo.y ) };
			extent( lo, hi );
			m.offset = { m.offset.x - lo.x, m.offset.y - lo.y };
		} break;
		case LEFT: m.offset.x -= lo.x; break;
		case RIGHT: m.offset.x += 1.0f - hi.x; break;
		case TOP: m.offset.y -= lo.y; break;
		case BOTTOM: m.offset.y += 1.0f - hi.y; break;
		case CENTER: m.offset = { m.offset.x + 0.5f - ( lo.x + hi.x ) * 0.5f, m.offset.y + 0.5f - ( lo.y + hi.y ) * 0.5f }; break;
	}
	return true;
}
bool limen::polymesh::alignToFace( pod::PolyMesh& mesh, int32_t face ) {
	if ( !::liveFace( mesh, face ) ) return false;
	const auto points = ::positionsOf( mesh, face );
	const V3 n = limen::polymesh::normal( mesh, face ), u = ::unit( points[1] - points[0] );
	if ( limen::vector::dot( n, n ) <= 0 || limen::vector::dot( u, u ) <= 0 ) return false;
	auto& m = mesh.faces[face].mapping;
	m.u = u;
	m.v = limen::vector::cross( u, n ); // (as the world's on a wall: u, v and the normal turn as x, -y and z)
	m.offset = { 0, 0 };
	const auto at = limen::polymesh::uvOf( m, points[0] );
	m.offset = { -at.x, -at.y };
	return true;
}
bool limen::polymesh::wrap( pod::PolyMesh& mesh, int32_t from, int32_t to ) {
	if ( !::liveFace( mesh, from ) || !::liveFace( mesh, to ) || from == to ) return false;
	int32_t shared = -1;
	for ( const auto half : limen::polymesh::halvesOf( mesh, to ) ) if ( mesh.halves[opposite( half )].face == from ) { shared = half; break; }
	if ( shared < 0 ) return false;
	const V3 a = mesh.vertices[limen::polymesh::from( mesh, shared )].position, b = mesh.vertices[mesh.halves[shared].vertex].position;
	const V3 axis = ::unit( b - a ), n1 = limen::polymesh::normal( mesh, from ), n2 = limen::polymesh::normal( mesh, to );
	if ( limen::vector::dot( axis, axis ) <= 0 ) return false;
	// (folded about the edge by the angle from one face's normal to the other's)
	const float angle = std::atan2( limen::vector::dot( limen::vector::cross( n1, n2 ), axis ), limen::vector::dot( n1, n2 ) );
	const auto& given = mesh.faces[from].mapping;
	pod::PolyMesh::Mapping m = given;
	m.u = ::rotated( given.u, axis, angle );
	m.v = ::rotated( given.v, axis, angle );
	// (the same at the edge: its start where it was)
	const auto was = limen::polymesh::uvOf( given, a ), now = limen::polymesh::uvOf( m, a );
	m.offset = { m.offset.x + was.x - now.x, m.offset.y + was.y - now.y };
	mesh.faces[to].mapping = m;
	return true;
}
void limen::polymesh::turn( pod::PolyMesh::Mapping& mapping, const pod::Vector3f& normal, float degrees ) {
	const V3 axis = ::unit( normal );
	if ( limen::vector::dot( axis, axis ) <= 0 ) return;
	const float angle = degrees * 3.14159265f / 180.0f;
	mapping.u = ::rotated( mapping.u, axis, angle );
	mapping.v = ::rotated( mapping.v, axis, angle );
}

int32_t limen::polymesh::pick( const pod::PolyMesh& mesh, const pod::Vector3f& origin, const pod::Vector3f& direction, float* distance ) {
	int32_t best = -1;
	float nearest = INFINITY;
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const V3 n = limen::polymesh::normal( mesh, (int32_t) f );
		const float facing = limen::vector::dot( direction, n );
		if ( !( facing < 0 ) ) continue; // (from behind, or along it)
		const auto points = ::positionsOf( mesh, (int32_t) f );
		const float t = limen::vector::dot( points[0] - origin, n ) / facing;
		if ( !( t > 0 ) || t >= nearest ) continue;
		// (where it meets its plane, inside its outline there: a crossing count, flat on the plane)
		const V3 at = origin + direction * t;
		const V3 u = ::unit( limen::vector::cross( n, std::fabs( n.x ) < 0.9f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 } ) ), v = limen::vector::cross( n, u );
		const V2 p = { limen::vector::dot( at, u ), limen::vector::dot( at, v ) };
		bool inside = false;
		for ( size_t i = 0, j = points.size() - 1; i < points.size(); j = i++ ) {
			const V2 a = { limen::vector::dot( points[i], u ), limen::vector::dot( points[i], v ) }, b = { limen::vector::dot( points[j], u ), limen::vector::dot( points[j], v ) };
			if ( ( a.y > p.y ) != ( b.y > p.y ) && p.x < ( b.x - a.x ) * ( p.y - a.y ) / ( b.y - a.y ) + a.x ) inside = !inside;
		}
		if ( !inside ) continue;
		nearest = t;
		best = (int32_t) f;
	}
	if ( distance ) *distance = nearest;
	return best;
}
void limen::polymesh::triangulate( const pod::PolyMesh& mesh, pod::PolyMesh::Triangles& out ) {
	out = {};
	limen::stl::vector<V3> normals( mesh.faces.size(), V3{ 0, 0, 0 } );
	limen::stl::vector<int32_t> order;
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		normals[f] = limen::polymesh::normal( mesh, (int32_t) f );
		order.emplace_back( (int32_t) f );
	}
	std::stable_sort( order.begin(), order.end(), [&]( int32_t a, int32_t b ) { return mesh.faces[a].material < mesh.faces[b].material; } );
	limen::stl::vector<V2> flat;
	limen::stl::vector<uint32_t> corners;
	for ( const auto face : order ) {
		const V3& n = normals[face];
		if ( limen::vector::dot( n, n ) <= 0 ) continue; // (no area: nothing to draw)
		const int32_t material = mesh.faces[face].material;
		if ( out.parts.empty() || out.parts.back().material != material ) out.parts.push_back( { material, (uint32_t) out.indices.size(), 0 } );
		// (flat on its plane: t, b and its normal turn as x, y and z do, so it is counter-clockwise there as it is round its normal)
		const V3 t = ::unit( limen::vector::cross( n, std::fabs( n.x ) < 0.9f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 } ) );
		const V3 b = limen::vector::cross( n, t );
		const auto halves = limen::polymesh::halvesOf( mesh, face );
		const uint32_t base = (uint32_t) out.vertices.size();
		flat.clear();
		for ( const auto half : halves ) {
			const auto& corner = mesh.vertices[mesh.halves[half].vertex];
			const V3& p = corner.position;
			flat.push_back( { limen::vector::dot( p, t ), limen::vector::dot( p, b ) } );
			out.vertices.push_back( { p, ::cornerNormal( mesh, half, normals ), limen::polymesh::uvOf( mesh.faces[face].mapping, p ), corner.paint } );
		}
		corners.clear();
		::ears( flat, corners );
		for ( size_t i = 0; i < corners.size(); i += 3 ) {
			for ( size_t k = 0; k < 3; ++k ) out.indices.emplace_back( base + corners[i + k] );
			out.faces.emplace_back( face );
		}
		out.parts.back().count = (uint32_t) out.indices.size() - out.parts.back().first;
	}
}

limen::stl::vector<limen::stl::string> limen::polymesh::validate( const pod::PolyMesh& mesh, float flatness ) {
	limen::stl::vector<limen::stl::string> problems;
	if ( mesh.halves.size() != mesh.edges.size() * 2 ) { problems.emplace_back( FMT_FORMAT( "{} halves for {} edges", mesh.halves.size(), mesh.edges.size() ) ); return problems; }
	limen::stl::vector<size_t> out( mesh.vertices.size(), 0 );
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) for ( int32_t k = 0; k < 2; ++k ) {
		const int32_t half = (int32_t) e * 2 + k;
		const auto& h = mesh.halves[half];
		if ( !::liveVertex( mesh, h.vertex ) ) { problems.emplace_back( FMT_FORMAT( "half {} goes to no vertex", half ) ); continue; }
		const int32_t from = limen::polymesh::from( mesh, half );
		if ( ::liveVertex( mesh, from ) ) ++out[from];
		if ( from == h.vertex ) problems.emplace_back( FMT_FORMAT( "half {} goes from its vertex to itself", half ) );
		if ( !::live( mesh, h.next ) || !::live( mesh, h.prev ) ) { problems.emplace_back( FMT_FORMAT( "half {}'s next or prev is gone", half ) ); continue; }
		if ( mesh.halves[h.next].prev != half ) problems.emplace_back( FMT_FORMAT( "half {}'s next does not lead back to it", half ) );
		if ( limen::polymesh::from( mesh, h.next ) != h.vertex ) problems.emplace_back( FMT_FORMAT( "half {} and its next do not meet", half ) );
		if ( h.face >= 0 && !::liveFace( mesh, h.face ) ) problems.emplace_back( FMT_FORMAT( "half {}'s face is gone", half ) );
		if ( mesh.halves[h.next].face != h.face ) problems.emplace_back( FMT_FORMAT( "half {} and its next are of other faces", half ) );
	}
	if ( !problems.empty() ) return problems; // (walking it would go astray)
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const int32_t first = mesh.faces[f].edge;
		if ( !::live( mesh, first ) || mesh.halves[first].face != (int32_t) f ) { problems.emplace_back( FMT_FORMAT( "face {}'s edge is not its own", f ) ); continue; }
		size_t sides = 0;
		int32_t half = first;
		do { ++sides; half = mesh.halves[half].next; } while ( half != first && sides <= mesh.halves.size() );
		if ( half != first ) problems.emplace_back( FMT_FORMAT( "face {} does not close", f ) );
		else if ( sides < 3 ) problems.emplace_back( FMT_FORMAT( "face {} has {} sides", f, sides ) );
	}
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) {
		const int32_t first = mesh.vertices[v].edge;
		if ( first < 0 ) { if ( out[v] ) problems.emplace_back( FMT_FORMAT( "vertex {} is said to be alone but has {} edges", v, out[v] ) ); continue; }
		if ( !::live( mesh, first ) || limen::polymesh::from( mesh, first ) != (int32_t) v ) { problems.emplace_back( FMT_FORMAT( "vertex {}'s edge is not out of it", v ) ); continue; }
		bool opens = false;
		size_t round = 0;
		int32_t half = first;
		do {
			if ( limen::polymesh::from( mesh, half ) != (int32_t) v ) break;
			opens |= mesh.halves[half].face < 0;
			++round;
			half = mesh.halves[opposite( half )].next;
		} while ( half != first && round <= mesh.halves.size() );
		if ( half != first || round != out[v] ) problems.emplace_back( FMT_FORMAT( "vertex {}'s ring has {} of its {} edges", v, round, out[v] ) );
		else if ( opens && mesh.halves[first].face >= 0 ) problems.emplace_back( FMT_FORMAT( "vertex {}'s edge is not its open one", v ) );
	}
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto points = ::positionsOf( mesh, (int32_t) f );
		const V3 n = ::newell( points );
		if ( ::length( n ) * 0.5f <= 1.0e-8f ) { problems.emplace_back( FMT_FORMAT( "face {} has no area", f ) ); continue; }
		const V3 c = limen::polymesh::center( mesh, (int32_t) f ), u = ::unit( n );
		float most = 0;
		for ( const auto& p : points ) most = std::max( most, std::fabs( limen::vector::dot( p - c, u ) ) );
		if ( most > flatness ) problems.emplace_back( FMT_FORMAT( "face {} is not flat: a corner {} m off it", f, most ) );
	}
	return problems;
}

namespace {
	constexpr uint32_t MAGIC = 0x4D504655; // "UFPM"
	constexpr uint16_t VERSION = 2; // (2: each vertex's paint)
	// edges not DEFAULT, by their vertices (as written) lower first, sorted: the same whatever order the edges were added in
	struct SmoothEdge { int32_t a, b; uint8_t smooth; };
	limen::stl::vector<SmoothEdge> smoothEdgesOf( const pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& index ) {
		limen::stl::vector<SmoothEdge> edges;
		for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone && mesh.edges[e].smooth != pod::PolyMesh::DEFAULT ) {
			const int32_t a = index[mesh.halves[e * 2].vertex], b = index[mesh.halves[e * 2 + 1].vertex];
			edges.push_back( { std::min( a, b ), std::max( a, b ), (uint8_t) mesh.edges[e].smooth } );
		}
		std::sort( edges.begin(), edges.end(), []( const SmoothEdge& x, const SmoothEdge& y ) { return x.a != y.a ? x.a < y.a : x.b < y.b; } );
		return edges;
	}
	limen::stl::vector<int32_t> written( const pod::PolyMesh& mesh ) { // (each vertex's index as written: gone ones left out)
		limen::stl::vector<int32_t> index( mesh.vertices.size(), -1 );
		int32_t count = 0;
		for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) index[v] = count++;
		return index;
	}
}
// header, vertices, materials, smoothing, faces (their vertices, material, mapping), edges not DEFAULT (their vertices, how)
void limen::polymesh::toStream( const pod::PolyMesh& mesh, limen::stl::writer& w ) {
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	const auto index = ::written( mesh );
	uint32_t count = 0;
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) ++count;
	w.varint( count );
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) { w.f32( v.position.x ); w.f32( v.position.y ); w.f32( v.position.z ); w.f32( v.paint ); }
	w.varint( mesh.materials.size() );
	for ( const auto& name : mesh.materials ) w.string( name );
	w.f32( mesh.smoothing );
	count = 0;
	for ( const auto& f : mesh.faces ) if ( !f.gone ) ++count;
	w.varint( count );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto vertices = limen::polymesh::verticesOf( mesh, (int32_t) f );
		w.varint( vertices.size() );
		for ( const auto v : vertices ) w.varint( index[v] );
		const auto& face = mesh.faces[f];
		w.zigzag( face.material );
		const auto& m = face.mapping;
		for ( const float value : { m.u.x, m.u.y, m.u.z, m.offset.x, m.v.x, m.v.y, m.v.z, m.offset.y, m.scale.x, m.scale.y } ) w.f32( value );
	}
	const auto edges = ::smoothEdgesOf( mesh, index );
	w.varint( edges.size() );
	for ( const auto& e : edges ) { w.varint( e.a ); w.varint( e.b ); w.u8( e.smooth ); }
}
bool limen::polymesh::fromStream( limen::stl::reader& r, pod::PolyMesh& mesh ) {
	mesh = {};
	if ( r.u32() != ::MAGIC || !r.ok() ) return false;
	const uint16_t version = r.u16();
	if ( version > ::VERSION ) return false; // (a newer build's)
	r.u16();
	// (a count no more than what is left could hold: a broken file asks for no more than it is)
	const auto counted = [&]( size_t least ) -> int64_t { const uint64_t n = r.varint(); return r.ok() && n * least <= r.remaining() ? (int64_t) n : -1; };
	const int64_t vertices = counted( 12 );
	if ( vertices < 0 ) return false;
	mesh.vertices.reserve( vertices );
	for ( int64_t i = 0; i < vertices; ++i ) {
		const float x = r.f32(), y = r.f32(), z = r.f32();
		const int32_t v = limen::polymesh::addVertex( mesh, { x, y, z } );
		if ( version >= 2 ) mesh.vertices[v].paint = r.f32();
	}
	const int64_t materials = counted( 1 );
	if ( materials < 0 ) return false;
	for ( int64_t i = 0; i < materials; ++i ) mesh.materials.emplace_back( r.string() );
	mesh.smoothing = r.f32();
	const int64_t faces = counted( 44 );
	if ( faces < 0 ) return false;
	limen::stl::vector<int32_t> loop;
	for ( int64_t i = 0; i < faces; ++i ) {
		const int64_t n = counted( 1 );
		if ( n < 0 ) return false;
		loop.clear();
		for ( int64_t k = 0; k < n; ++k ) loop.emplace_back( (int32_t) r.varint() );
		const int32_t material = (int32_t) r.zigzag();
		float mapping[10];
		for ( auto& value : mapping ) value = r.f32();
		if ( !r.ok() ) return false;
		const int32_t face = limen::polymesh::addFace( mesh, loop, material );
		if ( face < 0 ) return false;
		auto& m = mesh.faces[face].mapping;
		m.u = { mapping[0], mapping[1], mapping[2] };
		m.offset.x = mapping[3];
		m.v = { mapping[4], mapping[5], mapping[6] };
		m.offset.y = mapping[7];
		m.scale = { mapping[8], mapping[9] };
	}
	const int64_t edges = counted( 3 );
	if ( edges < 0 ) return false;
	for ( int64_t i = 0; i < edges; ++i ) {
		const int32_t a = (int32_t) r.varint(), b = (int32_t) r.varint();
		const uint8_t smooth = r.u8();
		if ( !r.ok() || !::liveVertex( mesh, a ) || !::liveVertex( mesh, b ) || smooth > pod::PolyMesh::SOFT ) return false;
		const int32_t half = limen::polymesh::find( mesh, a, b );
		if ( half >= 0 ) mesh.edges[edgeOf( half )].smooth = (pod::PolyMesh::Smooth) smooth;
	}
	return r.ok();
}

ext::json::Value limen::polymesh::encode( const pod::PolyMesh& mesh ) {
	ext::json::Value json;
	const auto index = ::written( mesh );
	const auto numbers = []( std::initializer_list<float> values ) { ext::json::Value array = ext::json::array(); for ( const auto v : values ) array.emplace_back( v ); return array; };
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) json["vertices"].emplace_back( v.paint != 0 ? numbers( { v.position.x, v.position.y, v.position.z, v.paint } ) : numbers( { v.position.x, v.position.y, v.position.z } ) ); // (its paint 4th, when it has some)
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto& face = mesh.faces[f];
		ext::json::Value entry;
		for ( const auto v : limen::polymesh::verticesOf( mesh, (int32_t) f ) ) entry["vertices"].emplace_back( index[v] );
		if ( face.material >= 0 ) entry["material"] = face.material;
		const auto& m = face.mapping;
		entry["u"] = numbers( { m.u.x, m.u.y, m.u.z, m.offset.x } );
		entry["v"] = numbers( { m.v.x, m.v.y, m.v.z, m.offset.y } );
		if ( m.scale.x != 1 || m.scale.y != 1 ) entry["scale"] = numbers( { m.scale.x, m.scale.y } );
		json["faces"].emplace_back( entry );
	}
	for ( const auto& e : ::smoothEdgesOf( mesh, index ) ) {
		ext::json::Value pair = ext::json::array();
		pair.emplace_back( e.a );
		pair.emplace_back( e.b );
		json[e.smooth == pod::PolyMesh::HARD ? "hard" : "soft"].emplace_back( pair );
	}
	for ( const auto& name : mesh.materials ) json["materials"].emplace_back( name );
	if ( mesh.smoothing != 0 ) json["smoothing"] = mesh.smoothing;
	return json;
}
bool limen::polymesh::decode( const ext::json::Value& json, pod::PolyMesh& mesh ) {
	mesh = {};
	if ( !json.is_object() ) return false;
	const auto vector = []( const ext::json::Value& array, size_t at, float fallback ) { return array.is_array() && at < array.size() ? array[at].as<float>( fallback ) : fallback; };
	if ( json.contains( "vertices" ) && json["vertices"].is_array() ) for ( size_t i = 0; i < json["vertices"].size(); ++i ) {
		const auto& p = json["vertices"][i];
		const int32_t v = limen::polymesh::addVertex( mesh, { vector( p, 0, 0 ), vector( p, 1, 0 ), vector( p, 2, 0 ) } );
		mesh.vertices[v].paint = vector( p, 3, 0 );
	}
	if ( json.contains( "materials" ) && json["materials"].is_array() ) for ( size_t i = 0; i < json["materials"].size(); ++i ) mesh.materials.emplace_back( json["materials"][i].as<limen::stl::string>( "" ) );
	if ( json.contains( "smoothing" ) ) mesh.smoothing = json["smoothing"].as<float>( 0.0f );
	if ( json.contains( "faces" ) && json["faces"].is_array() ) for ( size_t i = 0; i < json["faces"].size(); ++i ) {
		const auto& entry = json["faces"][i];
		if ( !entry.is_object() || !entry.contains( "vertices" ) || !entry["vertices"].is_array() ) return false;
		limen::stl::vector<int32_t> loop;
		for ( size_t k = 0; k < entry["vertices"].size(); ++k ) loop.emplace_back( entry["vertices"][k].as<int32_t>( -1 ) );
		const int32_t face = limen::polymesh::addFace( mesh, loop, entry.contains( "material" ) ? entry["material"].as<int32_t>( -1 ) : -1 );
		if ( face < 0 ) return false;
		auto& m = mesh.faces[face].mapping;
		if ( entry.contains( "u" ) ) { const auto& u = entry["u"]; m.u = { vector( u, 0, m.u.x ), vector( u, 1, m.u.y ), vector( u, 2, m.u.z ) }; m.offset.x = vector( u, 3, 0 ); }
		if ( entry.contains( "v" ) ) { const auto& v = entry["v"]; m.v = { vector( v, 0, m.v.x ), vector( v, 1, m.v.y ), vector( v, 2, m.v.z ) }; m.offset.y = vector( v, 3, 0 ); }
		if ( entry.contains( "scale" ) ) m.scale = { vector( entry["scale"], 0, 1 ), vector( entry["scale"], 1, 1 ) };
	}
	for ( const auto& [ key, smooth ] : { std::pair<const char*, pod::PolyMesh::Smooth>{ "hard", pod::PolyMesh::HARD }, { "soft", pod::PolyMesh::SOFT } } ) {
		if ( !json.contains( key ) || !json[key].is_array() ) continue;
		for ( size_t i = 0; i < json[key].size(); ++i ) {
			const int32_t a = (int32_t) vector( json[key][i], 0, -1 ), b = (int32_t) vector( json[key][i], 1, -1 );
			if ( !::liveVertex( mesh, a ) || !::liveVertex( mesh, b ) ) continue;
			const int32_t half = limen::polymesh::find( mesh, a, b );
			if ( half >= 0 ) mesh.edges[edgeOf( half )].smooth = smooth;
		}
	}
	return true;
}
