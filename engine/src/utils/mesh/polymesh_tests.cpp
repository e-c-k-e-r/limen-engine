#include <limen/utils/mesh/polymesh.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	typedef pod::Vector3f V3;

	limen::stl::string problems( const pod::PolyMesh& mesh ) {
		limen::stl::string list;
		for ( const auto& p : limen::polymesh::validate( mesh ) ) list += p + "; ";
		return list;
	}
	bool near( const V3& a, const V3& b, float eps = 1.0e-4f ) { return std::fabs( a.x - b.x ) <= eps && std::fabs( a.y - b.y ) <= eps && std::fabs( a.z - b.z ) <= eps; }
	V3 unit( const V3& v ) { return v * ( 1.0f / std::sqrt( limen::vector::dot( v, v ) ) ); }
	// every face facing away from `middle` (a convex mesh's)
	bool outward( const pod::PolyMesh& mesh, const V3& middle ) {
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
			if ( limen::vector::dot( limen::polymesh::normal( mesh, (int32_t) f ), limen::polymesh::center( mesh, (int32_t) f ) - middle ) <= 0 ) return false;
		}
		return true;
	}
	// what it is drawn as: each triangle turned as its face is, their area its faces'
	bool drawnAsItIs( const pod::PolyMesh& mesh, float& area ) {
		pod::PolyMesh::Triangles triangles;
		limen::polymesh::triangulate( mesh, triangles );
		area = 0;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) {
			const auto& a = triangles.vertices[triangles.indices[t * 3]].position;
			const auto& b = triangles.vertices[triangles.indices[t * 3 + 1]].position;
			const auto& c = triangles.vertices[triangles.indices[t * 3 + 2]].position;
			const V3 n = limen::vector::cross( b - a, c - a );
			if ( limen::vector::dot( n, limen::polymesh::normal( mesh, triangles.faces[t] ) ) <= 0 ) return false;
			area += 0.5f * std::sqrt( limen::vector::dot( n, n ) );
		}
		return true;
	}
	// a flat grid of n by n quads, facing up (its corner (i, j) at x = i, z = -j)
	pod::PolyMesh grid( int32_t n ) {
		pod::PolyMesh mesh;
		for ( int32_t j = 0; j <= n; ++j ) for ( int32_t i = 0; i <= n; ++i ) limen::polymesh::addVertex( mesh, { (float) i, 0, (float) -j } );
		const auto at = [&]( int32_t i, int32_t j ) { return j * ( n + 1 ) + i; };
		for ( int32_t j = 0; j < n; ++j ) for ( int32_t i = 0; i < n; ++i ) limen::polymesh::addFace( mesh, { at( i, j ), at( i + 1, j ), at( i + 1, j + 1 ), at( i, j + 1 ) } );
		return mesh;
	}
	int32_t edgeBetween( const pod::PolyMesh& mesh, int32_t a, int32_t b ) { const int32_t half = limen::polymesh::find( mesh, a, b ); return half < 0 ? -1 : limen::polymesh::edgeOf( half ); }
	// what it is, its elements in order, gone ones too (an operation that cannot be leaves it so)
	bool same( const pod::PolyMesh& a, const pod::PolyMesh& b ) {
		if ( a.vertices.size() != b.vertices.size() || a.halves.size() != b.halves.size() || a.faces.size() != b.faces.size() ) return false;
		for ( size_t i = 0; i < a.vertices.size(); ++i ) if ( a.vertices[i].edge != b.vertices[i].edge || a.vertices[i].gone != b.vertices[i].gone || !near( a.vertices[i].position, b.vertices[i].position, 0 ) ) return false;
		for ( size_t i = 0; i < a.halves.size(); ++i ) if ( a.halves[i].vertex != b.halves[i].vertex || a.halves[i].next != b.halves[i].next || a.halves[i].face != b.halves[i].face ) return false;
		for ( size_t i = 0; i < a.faces.size(); ++i ) if ( a.faces[i].edge != b.faces[i].edge || a.faces[i].gone != b.faces[i].gone ) return false;
		return true;
	}
}

// a box: eight corners, twelve edges, six faces of four, closed (no open side), each face out of it
TEST(PolyMesh_ABoxIsClosed, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { -1, 0, -1 }, { 1, 2, 1 } );
	EXPECT_EQ( faces.size(), (size_t) 6 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 0, 1, 0 } ) );
	for ( const auto face : faces ) {
		EXPECT_EQ( limen::polymesh::verticesOf( mesh, face ).size(), (size_t) 4 );
		EXPECT_NEAR( limen::polymesh::area( mesh, face ), 4.0f, 1.0e-5f );
	}
	for ( int32_t i = 0; i < 8; ++i ) {
		EXPECT_EQ( limen::polymesh::outgoing( mesh, i ).size(), (size_t) 3 );
		EXPECT_FALSE( limen::polymesh::onEdge( mesh, i ) );
	}
})

// a face shares an edge only the other way round, and is of three or more vertices, none twice
TEST(PolyMesh_FacesShareEdgesTheOtherWayRound, {
	pod::PolyMesh mesh;
	const int32_t a = limen::polymesh::addVertex( mesh, { 0, 0, 0 } ), b = limen::polymesh::addVertex( mesh, { 1, 0, 0 } ), c = limen::polymesh::addVertex( mesh, { 1, 0, -1 } ), d = limen::polymesh::addVertex( mesh, { 0, 0, -1 } ), x = limen::polymesh::addVertex( mesh, { 0.5f, 0, 1 } );
	EXPECT_GE( limen::polymesh::addFace( mesh, { a, b, c, d } ), 0 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 4 );
	EXPECT_TRUE( near( limen::polymesh::normal( mesh, 0 ), { 0, 1, 0 } ) );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { b, c, d, a } ), -1 );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { a, b, x } ), -1 );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { a, x } ), -1 );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { a, x, a } ), -1 );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { x, a, b } ), -1 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	const int32_t t = limen::polymesh::addFace( mesh, { b, a, x } ); // (b to a: as the quad turns, up)
	EXPECT_GE( t, 0 );
	EXPECT_TRUE( near( limen::polymesh::normal( mesh, t ), { 0, 1, 0 } ) );
	EXPECT_EQ( limen::polymesh::addFace( mesh, { a, x, b } ), -1 ); // (the same, from another corner)
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 5 );
	EXPECT_EQ( e, 6 ); EXPECT_EQ( f, 2 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_EQ( limen::polymesh::find( mesh, a, b ) ^ 1, limen::polymesh::find( mesh, b, a ) );
})

// the triangles of a fan added out of order (its middle between apart fans till they join): every order builds the same, valid at every step
TEST(PolyMesh_AFanAddedOutOfOrder, {
	for ( const auto& order : { limen::stl::vector<int32_t>{ 0, 1, 2, 3, 4, 5 }, { 0, 3, 1, 4, 2, 5 }, { 0, 2, 4, 1, 3, 5 }, { 5, 3, 1, 0, 4, 2 } } ) {
		pod::PolyMesh mesh;
		const int32_t middle = limen::polymesh::addVertex( mesh, { 0, 0, 0 } );
		limen::stl::vector<int32_t> ring;
		for ( int32_t i = 0; i < 6; ++i ) ring.emplace_back( limen::polymesh::addVertex( mesh, { std::cos( -i * 1.0471976f ), 0, std::sin( -i * 1.0471976f ) } ) ); // (round +y counter-clockwise)
		for ( const auto i : order ) {
			EXPECT_GE( limen::polymesh::addFace( mesh, { middle, ring[i], ring[( i + 1 ) % 6] } ), 0 );
			EXPECT_EQ( problems( mesh ), limen::stl::string() );
		}
		int32_t v, e, f;
		EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 6 );
		EXPECT_EQ( v, 7 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
		EXPECT_FALSE( limen::polymesh::onEdge( mesh, middle ) );
		EXPECT_EQ( limen::polymesh::outgoing( mesh, middle ).size(), (size_t) 6 );
		for ( size_t face = 0; face < mesh.faces.size(); ++face ) EXPECT_TRUE( near( limen::polymesh::normal( mesh, (int32_t) face ), { 0, 1, 0 } ) );
	}
})

// a face taken out leaves its edges another face has, open on its side; the last face round a vertex takes it with it (unless kept); a vertex takes its
// faces; compacted, it is the same mesh in fewer elements
TEST(PolyMesh_TakingOut, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	limen::polymesh::removeFace( mesh, faces[1] ); // (its top)
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 4 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 5 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	for ( size_t i = 0; i < faces.size(); ++i ) if ( i != 1 ) {
		limen::polymesh::removeFace( mesh, faces[i] );
		EXPECT_EQ( problems( mesh ), limen::stl::string() );
	}
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 0 ); EXPECT_EQ( e, 0 ); EXPECT_EQ( f, 0 );

	pod::PolyMesh kept;
	limen::polymesh::box( kept, { 0, 0, 0 }, { 1, 1, 1 } );
	for ( int32_t face = 0; face < 6; ++face ) limen::polymesh::removeFace( kept, face, true );
	EXPECT_EQ( limen::polymesh::count( kept, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 0 );
	EXPECT_EQ( problems( kept ), limen::stl::string() );
	EXPECT_GE( limen::polymesh::addFace( kept, { 0, 1, 3 } ), 0 ); // (alone, they are added again)

	pod::PolyMesh corner;
	limen::polymesh::box( corner, { 0, 0, 0 }, { 1, 1, 1 } );
	limen::polymesh::removeVertex( corner, 0 );
	EXPECT_EQ( limen::polymesh::count( corner, v, e, f ), (size_t) 6 );
	EXPECT_EQ( v, 7 ); EXPECT_EQ( e, 9 ); EXPECT_EQ( f, 3 );
	EXPECT_EQ( problems( corner ), limen::stl::string() );
	const auto encoded = limen::polymesh::encode( corner );
	limen::polymesh::compact( corner );
	EXPECT_EQ( corner.vertices.size(), (size_t) 7 ); EXPECT_EQ( corner.edges.size(), (size_t) 9 ); EXPECT_EQ( corner.faces.size(), (size_t) 3 );
	EXPECT_EQ( problems( corner ), limen::stl::string() );
	EXPECT_TRUE( encoded == limen::polymesh::encode( corner ) );
})

// a concave face is cut by its ears: n - 2 triangles turned as it is, its area theirs; its corners' uv its mapping's (a floor's: x and z)
TEST(PolyMesh_AConcaveFaceIsCutByItsEars, {
	pod::PolyMesh mesh;
	limen::stl::vector<int32_t> l;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 1, 0, -1 }, V3{ 1, 0, -2 }, V3{ 0, 0, -2 } } ) l.emplace_back( limen::polymesh::addVertex( mesh, p ) );
	const int32_t face = limen::polymesh::addFace( mesh, l, limen::polymesh::material( mesh, "floor" ) );
	EXPECT_GE( face, 0 );
	EXPECT_NEAR( limen::polymesh::area( mesh, face ), 3.0f, 1.0e-5f );
	pod::PolyMesh::Triangles triangles;
	limen::polymesh::triangulate( mesh, triangles );
	EXPECT_EQ( triangles.faces.size(), (size_t) 4 );
	EXPECT_EQ( triangles.parts.size(), (size_t) 1 );
	EXPECT_EQ( triangles.parts[0].material, 0 );
	EXPECT_EQ( triangles.parts[0].count, 12u );
	float area = 0;
	EXPECT_TRUE( drawnAsItIs( mesh, area ) );
	EXPECT_NEAR( area, 3.0f, 1.0e-5f );
	for ( const auto& corner : triangles.vertices ) {
		EXPECT_TRUE( near( corner.normal, { 0, 1, 0 } ) );
		EXPECT_NEAR( corner.uv.x, corner.position.x, 1.0e-6f );
		EXPECT_NEAR( corner.uv.y, corner.position.z, 1.0e-6f );
	}
	// (a corner on a side, between two in a line: no triangle of no area, none over it)
	pod::PolyMesh line;
	limen::stl::vector<int32_t> q;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 1, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 0, 0, -1 } } ) q.emplace_back( limen::polymesh::addVertex( line, p ) );
	limen::polymesh::addFace( line, q );
	EXPECT_TRUE( drawnAsItIs( line, area ) );
	EXPECT_NEAR( area, 2.0f, 1.0e-5f );
	limen::polymesh::triangulate( line, triangles );
	EXPECT_EQ( triangles.faces.size(), (size_t) 3 );
})

// faces meet smoothly across an edge within the mesh's `smoothing` or marked soft, never across a hard one: a cylinder's sides round, its caps flat
TEST(PolyMesh_Smoothing, {
	pod::PolyMesh mesh;
	limen::polymesh::cylinder( mesh, { -1, 0, -1 }, { 1, 2, 1 }, 16 );
	const auto sideCorners = [&]( bool radial ) {
		pod::PolyMesh::Triangles triangles;
		limen::polymesh::triangulate( mesh, triangles );
		bool all = true;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) for ( size_t k = 0; k < 3; ++k ) {
			const auto& corner = triangles.vertices[triangles.indices[t * 3 + k]];
			const V3 face = limen::polymesh::normal( mesh, triangles.faces[t] );
			const bool cap = std::fabs( face.y ) > 0.5f;
			const V3 want = cap || !radial ? face : unit( V3{ corner.position.x, 0, corner.position.z } );
			all &= near( corner.normal, want );
		}
		return all;
	};
	EXPECT_TRUE( sideCorners( false ) );
	mesh.smoothing = 30;
	EXPECT_TRUE( sideCorners( true ) );
	mesh.smoothing = 0;
	for ( auto& edge : mesh.edges ) edge.smooth = pod::PolyMesh::SOFT;
	for ( size_t f = 0; f < 2; ++f ) for ( const auto half : limen::polymesh::halvesOf( mesh, (int32_t) f ) ) mesh.edges[limen::polymesh::edgeOf( half )].smooth = pod::PolyMesh::HARD; // (the caps' rims)
	EXPECT_TRUE( sideCorners( true ) );
	// (one hard edge down a side: its two corners each of their own side)
	mesh.smoothing = 30;
	const int32_t seam = limen::polymesh::find( mesh, 0, 1 );
	EXPECT_GE( seam, 0 );
	mesh.edges[limen::polymesh::edgeOf( seam )].smooth = pod::PolyMesh::HARD;
	EXPECT_FALSE( sideCorners( true ) );
	// (a box all soft: its corners' normals out along their diagonals)
	pod::PolyMesh box;
	limen::polymesh::box( box, { -1, -1, -1 }, { 1, 1, 1 } );
	for ( auto& edge : box.edges ) edge.smooth = pod::PolyMesh::SOFT;
	pod::PolyMesh::Triangles triangles;
	limen::polymesh::triangulate( box, triangles );
	for ( const auto& corner : triangles.vertices ) EXPECT_TRUE( near( corner.normal, unit( corner.position ) ) );
})

// a face's texture is the world's by the axis it faces most (v down a wall), scaled in metres a repeat and offset
TEST(PolyMesh_Mapping, {
	auto m = limen::polymesh::mappingOf( { 0, 1, 0 } );
	EXPECT_TRUE( near( m.u, { 1, 0, 0 } ) && near( m.v, { 0, 0, 1 } ) );
	m = limen::polymesh::mappingOf( { -1, 0, 0 } );
	EXPECT_TRUE( near( m.u, { 0, 0, -1 } ) && near( m.v, { 0, -1, 0 } ) );
	m = limen::polymesh::mappingOf( { 0, 0.3f, -0.9f } );
	EXPECT_TRUE( near( m.u, { 1, 0, 0 } ) && near( m.v, { 0, -1, 0 } ) );
	m = limen::polymesh::mappingOf( { 0, 1, 0 } );
	m.scale = { 2, 2 };
	m.offset = { 0.5f, 0.25f };
	const auto uv = limen::polymesh::uvOf( m, { 4, 0, 2 } );
	EXPECT_NEAR( uv.x, 2.5f, 1.0e-6f );
	EXPECT_NEAR( uv.y, 1.25f, 1.0e-6f );
	// (a box's walls: their tops' v less than their bottoms')
	pod::PolyMesh mesh;
	limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 3, 1 } );
	pod::PolyMesh::Triangles triangles;
	limen::polymesh::triangulate( mesh, triangles );
	for ( const auto& corner : triangles.vertices ) if ( std::fabs( corner.normal.y ) < 0.5f ) EXPECT_NEAR( corner.uv.y, -corner.position.y, 1.0e-6f );
})

// shapes are closed meshes of faces out of them (V - E + F = 2), drawn as they are: a wedge, stairs of concave sides, a cylinder
TEST(PolyMesh_Shapes, {
	const auto check = [&]( pod::PolyMesh& mesh, int32_t vertices, int32_t faces, float volume ) {
		int32_t v, e, f;
		EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
		EXPECT_EQ( v, vertices ); EXPECT_EQ( f, faces ); EXPECT_EQ( v - e + f, 2 );
		EXPECT_EQ( problems( mesh ), limen::stl::string() );
		float area = 0;
		EXPECT_TRUE( drawnAsItIs( mesh, area ) );
		// (its volume, from its triangles: the divergence's)
		pod::PolyMesh::Triangles triangles;
		limen::polymesh::triangulate( mesh, triangles );
		float inside = 0;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) {
			const auto& a = triangles.vertices[triangles.indices[t * 3]].position;
			const auto& b = triangles.vertices[triangles.indices[t * 3 + 1]].position;
			const auto& c = triangles.vertices[triangles.indices[t * 3 + 2]].position;
			inside += limen::vector::dot( a, limen::vector::cross( b, c ) ) / 6.0f;
		}
		EXPECT_NEAR( inside, volume, 1.0e-3f );
	};
	pod::PolyMesh wedge;
	limen::polymesh::wedge( wedge, { 0, 0, 0 }, { 2, 1, 3 } );
	check( wedge, 6, 5, 3.0f );
	EXPECT_EQ( limen::polymesh::verticesOf( wedge, 0 ).size(), (size_t) 3 );
	pod::PolyMesh stairs;
	limen::polymesh::stairs( stairs, { 0, 0, 0 }, { 1, 2, 4 }, 4 );
	check( stairs, 20, 12, 5.0f ); // (steps of 1 x 0.5 x 1: 4 + 3 + 2 + 1 of them)
	pod::PolyMesh cylinder;
	limen::polymesh::cylinder( cylinder, { -1, 0, -1 }, { 1, 1, 1 }, 16 );
	check( cylinder, 32, 18, 16 * 0.5f * std::sin( 6.28318531f / 16 ) );
})

// on disk and back: the same vertices and faces in the same order, their materials, mappings and edges; what is gone left out
TEST(PolyMesh_OnDiskAndBack, {
	pod::PolyMesh mesh;
	const int32_t brick = limen::polymesh::material( mesh, "materials/brick" ), floor = limen::polymesh::material( mesh, "materials/floor" );
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 4, 3, 4 }, brick );
	limen::polymesh::stairs( mesh, { 0.5f, 0, 0.5f }, { 1.5f, 1, 2.5f }, 3, floor );
	mesh.faces[faces[1]].mapping.scale = { 2, 0.5f };
	mesh.faces[faces[1]].mapping.offset = { 0.25f, -0.125f };
	mesh.smoothing = 15;
	mesh.edges[3].smooth = pod::PolyMesh::HARD;
	mesh.edges[5].smooth = pod::PolyMesh::SOFT;
	limen::polymesh::removeFace( mesh, faces[0] );
	for ( auto& v : mesh.vertices ) v.position.y += 0.1f; // (numbers JSON does not write short)
	mesh.faces[faces[1]].mapping.offset.x = 1.0f / 3.0f;
	limen::stl::writer written;
	limen::polymesh::toStream( mesh, written );
	const auto bytes = written.data();
	pod::PolyMesh back;
	limen::stl::reader reader( bytes.data(), bytes.size() );
	EXPECT_TRUE( limen::polymesh::fromStream( reader, back ) );
	EXPECT_EQ( problems( back ), limen::stl::string() );
	// (as JSON, the same: its bytes the same)
	const auto json = limen::polymesh::encode( mesh );
	pod::PolyMesh edited;
	EXPECT_TRUE( limen::polymesh::decode( json, edited ) );
	limen::stl::writer again;
	limen::polymesh::toStream( edited, again );
	EXPECT_TRUE( again.data() == bytes );
	limen::polymesh::compact( mesh );
	EXPECT_EQ( back.vertices.size(), mesh.vertices.size() );
	EXPECT_EQ( back.faces.size(), mesh.faces.size() );
	EXPECT_EQ( back.edges.size(), mesh.edges.size() );
	EXPECT_TRUE( back.materials == mesh.materials );
	EXPECT_EQ( back.smoothing, mesh.smoothing );
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) EXPECT_TRUE( near( back.vertices[v].position, mesh.vertices[v].position, 0 ) );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
		EXPECT_TRUE( limen::polymesh::verticesOf( back, (int32_t) f ) == limen::polymesh::verticesOf( mesh, (int32_t) f ) );
		EXPECT_EQ( back.faces[f].material, mesh.faces[f].material );
		const auto& a = back.faces[f].mapping;
		const auto& b = mesh.faces[f].mapping;
		EXPECT_TRUE( near( a.u, b.u, 0 ) && near( a.v, b.v, 0 ) && a.offset.x == b.offset.x && a.offset.y == b.offset.y && a.scale.x == b.scale.x && a.scale.y == b.scale.y );
	}
	size_t hard = 0, soft = 0;
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) {
		const int32_t half = limen::polymesh::find( back, mesh.halves[e * 2 + 1].vertex, mesh.halves[e * 2].vertex );
		EXPECT_GE( half, 0 );
		if ( half < 0 ) continue;
		EXPECT_EQ( (int) back.edges[limen::polymesh::edgeOf( half )].smooth, (int) mesh.edges[e].smooth );
		hard += mesh.edges[e].smooth == pod::PolyMesh::HARD;
		soft += mesh.edges[e].smooth == pod::PolyMesh::SOFT;
	}
	EXPECT_EQ( hard, (size_t) 1 ); EXPECT_EQ( soft, (size_t) 1 );
	EXPECT_TRUE( limen::polymesh::encode( back ) == json );
	// (cut short, or a face that cannot be: it is not read)
	for ( size_t cut : { (size_t) 3, (size_t) 20, bytes.size() / 2, bytes.size() - 1 } ) {
		limen::stl::reader shorter( bytes.data(), cut );
		EXPECT_FALSE( limen::polymesh::fromStream( shorter, back ) );
	}
	auto broken = json;
	broken["faces"].emplace_back( json["faces"][0] );
	EXPECT_FALSE( limen::polymesh::decode( broken, back ) );
})

// turned inside out (a room): every face the other way, its materials, mappings and edges kept, closed as it was
TEST(PolyMesh_Flip, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { -2, 0, -2 }, { 2, 3, 2 }, limen::polymesh::material( mesh, "wall" ) );
	mesh.faces[faces[2]].mapping.offset = { 0.5f, 0.25f };
	mesh.edges[4].smooth = pod::PolyMesh::HARD;
	const auto hard = std::make_pair( mesh.halves[8].vertex, mesh.halves[9].vertex );
	limen::polymesh::flip( mesh );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( f, 6 );
	for ( int32_t face = 0; face < f; ++face ) {
		EXPECT_LT( limen::vector::dot( limen::polymesh::normal( mesh, face ), limen::polymesh::center( mesh, face ) - V3{ 0, 1.5f, 0 } ), 0.0f );
		EXPECT_EQ( mesh.faces[face].material, 0 );
	}
	EXPECT_EQ( mesh.faces[faces[2]].mapping.offset.x, 0.5f );
	EXPECT_EQ( (int) mesh.edges[limen::polymesh::edgeOf( limen::polymesh::find( mesh, hard.first, hard.second ) )].smooth, (int) pod::PolyMesh::HARD );
})

// a ray meets the first face in front of it (a room's far wall from inside, not its near one from behind), in its outline (a concave one's notch is none)
TEST(PolyMesh_Pick, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { -2, 0, -2 }, { 2, 3, 2 } );
	float t = 0;
	EXPECT_EQ( limen::polymesh::pick( mesh, { 0, 1, 10 }, { 0, 0, -1 }, &t ), faces[2] ); // (+z's side, from outside)
	EXPECT_NEAR( t, 8.0f, 1.0e-5f );
	EXPECT_EQ( limen::polymesh::pick( mesh, { 0, 1, 10 }, { 0, 0, 1 } ), -1 );
	limen::polymesh::flip( mesh );
	EXPECT_EQ( limen::polymesh::pick( mesh, { 0, 1, 0 }, { 0, 0, -2 }, &t ), faces[4] ); // (from inside: the far wall, -z's: a box's sides are +z, +x, -z, -x)
	EXPECT_NEAR( t, 1.0f, 1.0e-5f );
	pod::PolyMesh l;
	limen::stl::vector<int32_t> loop;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 1, 0, -1 }, V3{ 1, 0, -2 }, V3{ 0, 0, -2 } } ) loop.emplace_back( limen::polymesh::addVertex( l, p ) );
	limen::polymesh::addFace( l, loop );
	EXPECT_EQ( limen::polymesh::pick( l, { 0.5f, 1, -1.5f }, { 0, -1, 0 } ), 0 );
	EXPECT_EQ( limen::polymesh::pick( l, { 1.5f, 1, -1.5f }, { 0, -1, 0 } ), -1 ); // (its notch)
})

// what is wrong is reported: a broken link, a face not flat
TEST(PolyMesh_Validation, {
	pod::PolyMesh mesh;
	limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	auto broken = mesh;
	broken.halves[0].next = broken.halves[2].next;
	EXPECT_FALSE( limen::polymesh::validate( broken ).empty() );
	auto bent = mesh;
	bent.vertices[limen::polymesh::verticesOf( bent, 1 )[0]].position.y += 0.1f;
	const auto reported = limen::polymesh::validate( bent );
	EXPECT_FALSE( reported.empty() );
	bool flat = false;
	for ( const auto& p : reported ) flat |= p.find( "not flat" ) != limen::stl::string::npos;
	EXPECT_TRUE( flat );
})

// a box's top pulled up: a box twice as tall, closed, each face out of it; the top the same face (its material and texture), a wall each of its edges in
// its material, as big as its texture; the old top's rim an edge loop round its middle, the walls' uprights a ring
TEST(PolyMesh_ExtrudeATop, {
	pod::PolyMesh mesh;
	const int32_t brick = limen::polymesh::material( mesh, "brick" );
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	const int32_t top = faces[1];
	mesh.faces[top].material = brick;
	mesh.faces[top].mapping.scale = { 2, 2 };
	mesh.faces[top].mapping.offset = { 0.5f, 0.25f };
	const auto rim = limen::polymesh::verticesOf( mesh, top );
	const int32_t soft = edgeBetween( mesh, rim[0], rim[1] );
	mesh.edges[soft].smooth = pod::PolyMesh::SOFT;
	limen::stl::vector<int32_t> walls;
	EXPECT_TRUE( limen::polymesh::extrude( mesh, { top }, { 0, 1, 0 }, &walls ) );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( e, 20 ); EXPECT_EQ( f, 10 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 0.5f, 1, 0.5f } ) );
	EXPECT_NEAR( limen::polymesh::center( mesh, top ).y, 2.0f, 1.0e-5f );
	EXPECT_EQ( mesh.faces[top].material, brick );
	EXPECT_EQ( mesh.faces[top].mapping.offset.x, 0.5f );
	EXPECT_EQ( walls.size(), (size_t) 4 );
	for ( const auto wall : walls ) {
		EXPECT_EQ( mesh.faces[wall].material, brick );
		EXPECT_EQ( mesh.faces[wall].mapping.scale.x, 2.0f );
		EXPECT_NEAR( limen::polymesh::area( mesh, wall ), 1.0f, 1.0e-5f );
	}
	EXPECT_EQ( (int) mesh.edges[soft].smooth, (int) pod::PolyMesh::SOFT ); // (the old rim's, kept)
	const auto moved = limen::polymesh::verticesOf( mesh, top );
	EXPECT_EQ( (int) mesh.edges[edgeBetween( mesh, moved[0], moved[1] )].smooth, (int) pod::PolyMesh::SOFT ); // (and the top's)

	const auto round = limen::polymesh::loop( mesh, soft );
	EXPECT_EQ( round.size(), (size_t) 4 );
	for ( size_t i = 1; i < rim.size(); ++i ) EXPECT_TRUE( std::find( round.begin(), round.end(), edgeBetween( mesh, rim[i], rim[( i + 1 ) % rim.size()] ) ) != round.end() );
	const auto uprights = limen::polymesh::ring( mesh, edgeBetween( mesh, rim[0], moved[0] ) );
	EXPECT_EQ( uprights.size(), (size_t) 4 );
	for ( size_t i = 0; i < rim.size(); ++i ) EXPECT_TRUE( std::find( uprights.begin(), uprights.end(), edgeBetween( mesh, rim[i], moved[i] ) ) != uprights.end() );
	EXPECT_EQ( limen::polymesh::loop( mesh, edgeBetween( mesh, moved[0], moved[1] ) ).size(), (size_t) 1 ); // (its corners are of three edges)
})

// faces of a plane pulled up as one: walls only round their rim (none between them), what is outside them where it was; a lone face's walls are open below
TEST(PolyMesh_ExtrudeARegion, {
	auto mesh = grid( 3 );
	const int32_t middle = 4, beside = 5;
	limen::stl::vector<int32_t> walls;
	EXPECT_TRUE( limen::polymesh::extrude( mesh, { middle, beside }, { 0, 0.5f, 0 }, &walls ) );
	EXPECT_EQ( walls.size(), (size_t) 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 12 ); // (the grid's rim, as it was)
	EXPECT_EQ( v, 16 + 6 ); EXPECT_EQ( f, 9 + 6 );
	EXPECT_NEAR( limen::polymesh::center( mesh, middle ).y, 0.5f, 1.0e-5f );
	EXPECT_NEAR( limen::polymesh::center( mesh, 0 ).y, 0.0f, 1.0e-5f );
	EXPECT_GE( edgeBetween( mesh, limen::polymesh::verticesOf( mesh, middle )[1], limen::polymesh::verticesOf( mesh, middle )[2] ), 0 );

	pod::PolyMesh lone;
	limen::polymesh::addFace( lone, { limen::polymesh::addVertex( lone, { 0, 0, 0 } ), limen::polymesh::addVertex( lone, { 1, 0, 0 } ), limen::polymesh::addVertex( lone, { 1, 0, -1 } ), limen::polymesh::addVertex( lone, { 0, 0, -1 } ) } );
	EXPECT_TRUE( limen::polymesh::extrude( lone, { 0 }, { 0, 1, 0 } ) );
	EXPECT_EQ( limen::polymesh::count( lone, v, e, f ), (size_t) 4 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( f, 5 );
	EXPECT_EQ( problems( lone ), limen::stl::string() );
	EXPECT_TRUE( outward( lone, { 0.5f, 0.5f, -0.5f } ) );
	EXPECT_FALSE( limen::polymesh::extrude( lone, {}, { 0, 1, 0 } ) );
	EXPECT_FALSE( limen::polymesh::extrude( lone, { 9 }, { 0, 1, 0 } ) );
})

// an edge cut at a point along it (in both its faces, as smooth as it was); a face cut in two by an edge between two of its corners, that edge taken out again
// (the face as it was, by its index); an edge of a grid collapsed (its two faces triangles)
TEST(PolyMesh_SplitConnectDissolveCollapse, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 2, 2, 2 } );
	const int32_t top = faces[1];
	const auto corners = limen::polymesh::verticesOf( mesh, top );
	const int32_t edge = edgeBetween( mesh, corners[0], corners[1] );
	mesh.edges[edge].smooth = pod::PolyMesh::HARD;
	const int32_t cut = limen::polymesh::split( mesh, edge, 0.25f );
	EXPECT_GE( cut, 0 );
	EXPECT_TRUE( near( mesh.vertices[cut].position, mesh.vertices[corners[0]].position + ( mesh.vertices[corners[1]].position - mesh.vertices[corners[0]].position ) * 0.25f ) );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 9 ); EXPECT_EQ( e, 13 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_EQ( limen::polymesh::verticesOf( mesh, top ).size(), (size_t) 5 );
	EXPECT_EQ( (int) mesh.edges[edgeBetween( mesh, corners[0], cut )].smooth, (int) pod::PolyMesh::HARD );
	EXPECT_EQ( (int) mesh.edges[edgeBetween( mesh, cut, corners[1] )].smooth, (int) pod::PolyMesh::HARD );
	EXPECT_EQ( limen::polymesh::split( mesh, edge, 0 ), -1 );

	EXPECT_FALSE( limen::polymesh::connect( mesh, cut, corners[1] ) ); // (an edge already)
	EXPECT_TRUE( limen::polymesh::connect( mesh, cut, corners[2] ) );
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( e, 14 ); EXPECT_EQ( f, 7 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_EQ( limen::polymesh::verticesOf( mesh, top ).size(), (size_t) 3 ); // (its part from the one to the other keeps its index)
	float area = 0;
	EXPECT_TRUE( drawnAsItIs( mesh, area ) );
	EXPECT_NEAR( area, 24.0f, 1.0e-4f );
	EXPECT_TRUE( limen::polymesh::dissolve( mesh, edgeBetween( mesh, cut, corners[2] ) ) );
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( e, 13 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( limen::polymesh::verticesOf( mesh, top ).size(), (size_t) 5 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );

	auto flat = grid( 2 ); // (its corner (i, j) is j * 3 + i)
	const int32_t one = limen::polymesh::collapse( flat, edgeBetween( flat, 3, 4 ) );
	EXPECT_TRUE( one == 3 || one == 4 );
	EXPECT_TRUE( near( flat.vertices[one].position, { 0.5f, 0, -1 } ) );
	EXPECT_EQ( limen::polymesh::count( flat, v, e, f ), (size_t) 8 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 11 ); EXPECT_EQ( f, 4 );
	EXPECT_EQ( problems( flat ), limen::stl::string() );
	EXPECT_EQ( limen::polymesh::verticesOf( flat, 0 ).size(), (size_t) 3 );
	EXPECT_EQ( limen::polymesh::verticesOf( flat, 2 ).size(), (size_t) 3 );
	EXPECT_EQ( limen::polymesh::verticesOf( flat, 1 ).size(), (size_t) 4 );
})

// what cannot be done leaves the mesh as it was: two corners of a face across it merged (the face would go round one twice), an open edge dissolved,
// a vertex gone merged
TEST(PolyMesh_WhatCannotBeLeavesItAsItWas, {
	auto mesh = grid( 1 );
	const auto before = mesh;
	EXPECT_EQ( limen::polymesh::merge( mesh, { 0, 3 } ), -1 );
	EXPECT_TRUE( same( mesh, before ) );
	EXPECT_FALSE( limen::polymesh::dissolve( mesh, edgeBetween( mesh, 0, 1 ) ) );
	EXPECT_FALSE( limen::polymesh::connect( mesh, 0, 1 ) );
	EXPECT_TRUE( same( mesh, before ) );
	EXPECT_EQ( limen::polymesh::merge( mesh, { 0, 7 } ), -1 );
	EXPECT_TRUE( same( mesh, before ) );
	EXPECT_EQ( limen::polymesh::merge( mesh, { 2 } ), 2 );
	// (two corners of a face along it: it is a triangle)
	EXPECT_EQ( limen::polymesh::merge( mesh, { 0, 1 } ), 0 );
	EXPECT_EQ( limen::polymesh::verticesOf( mesh, 0 ).size(), (size_t) 3 );
	EXPECT_TRUE( near( mesh.vertices[0].position, { 0.5f, 0, 0 } ) );
	EXPECT_TRUE( mesh.vertices[1].gone );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
})

// a grid's edge loop runs through its inner corners to its rim; its ring across its faces; a face grown takes those beside it, shrunk gives them back
TEST(PolyMesh_Selections, {
	const auto mesh = grid( 3 );
	const auto at = []( int32_t i, int32_t j ) { return j * 4 + i; };
	const int32_t middle = edgeBetween( mesh, at( 1, 1 ), at( 2, 1 ) );
	const auto row = limen::polymesh::loop( mesh, middle );
	EXPECT_EQ( row.size(), (size_t) 3 );
	EXPECT_EQ( row[1], middle ); // (in order along it, either way)
	EXPECT_EQ( std::min( row[0], row[2] ), std::min( edgeBetween( mesh, at( 0, 1 ), at( 1, 1 ) ), edgeBetween( mesh, at( 2, 1 ), at( 3, 1 ) ) ) );
	EXPECT_EQ( std::max( row[0], row[2] ), std::max( edgeBetween( mesh, at( 0, 1 ), at( 1, 1 ) ), edgeBetween( mesh, at( 2, 1 ), at( 3, 1 ) ) ) );
	const auto across = limen::polymesh::ring( mesh, middle );
	EXPECT_EQ( across.size(), (size_t) 4 );
	for ( int32_t j = 0; j <= 3; ++j ) EXPECT_TRUE( std::find( across.begin(), across.end(), edgeBetween( mesh, at( 1, j ), at( 2, j ) ) ) != across.end() );
	EXPECT_EQ( limen::polymesh::loop( mesh, edgeBetween( mesh, at( 0, 0 ), at( 1, 0 ) ) ).size(), (size_t) 1 ); // (its rim's: of three edges, or open)

	const auto grown = limen::polymesh::grow( mesh, { 4 } );
	EXPECT_TRUE( grown == limen::stl::vector<int32_t>( { 1, 3, 4, 5, 7 } ) );
	EXPECT_TRUE( limen::polymesh::shrink( mesh, grown ) == limen::stl::vector<int32_t>( { 4 } ) );
	EXPECT_EQ( limen::polymesh::grow( mesh, grown ).size(), (size_t) 9 );
	EXPECT_EQ( limen::polymesh::shrink( mesh, limen::polymesh::grow( mesh, grown ) ).size(), (size_t) 9 ); // (the mesh's own rim is no other face's)
})

// a box clipped through its middle: the half kept closed by a cap (flat, out of it), as high as the plane; cut only, both halves there; clipped slanting
TEST(PolyMesh_Clip, {
	int32_t v, e, f;
	pod::PolyMesh low;
	limen::polymesh::box( low, { 0, 0, 0 }, { 2, 2, 2 } );
	EXPECT_TRUE( limen::polymesh::clip( low, { 0, 1, 0 }, { 0, 1, 0 }, -1 ) );
	limen::polymesh::compact( low );
	EXPECT_EQ( limen::polymesh::count( low, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( low ), limen::stl::string() );
	EXPECT_TRUE( outward( low, { 1, 0.5f, 1 } ) );
	float top = -1;
	for ( const auto& p : low.vertices ) top = std::max( top, p.position.y );
	EXPECT_NEAR( top, 1.0f, 1.0e-5f );

	pod::PolyMesh both;
	limen::polymesh::box( both, { 0, 0, 0 }, { 2, 2, 2 } );
	EXPECT_TRUE( limen::polymesh::clip( both, { 0, 1, 0 }, { 0, 1, 0 }, 0 ) );
	EXPECT_EQ( limen::polymesh::count( both, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( e, 20 ); EXPECT_EQ( f, 10 );
	EXPECT_EQ( problems( both ), limen::stl::string() );

	pod::PolyMesh slant;
	limen::polymesh::box( slant, { 0, 0, 0 }, { 2, 2, 2 } );
	EXPECT_TRUE( limen::polymesh::clip( slant, { 1, 1, 1 }, { 1, 1, 0 }, 1 ) );
	EXPECT_EQ( limen::polymesh::count( slant, v, e, f ), (size_t) 0 );
	EXPECT_EQ( problems( slant ), limen::stl::string() );
	EXPECT_TRUE( outward( slant, { 1.6f, 1.6f, 1 } ) );
	float area = 0;
	EXPECT_TRUE( drawnAsItIs( slant, area ) );
	EXPECT_NEAR( area, 2 * 2 + 2 * 4 + 2 * std::sqrt( 8.0f ), 1.0e-3f ); // (half the box past the diagonal: two triangles, two squares, the cap)
})

// a box's top inset: a smaller top in a ring of faces in its plane (its texture), still closed; a corner turned back on itself cannot be
TEST(PolyMesh_Inset, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 2, 2, 2 } );
	mesh.faces[faces[1]].mapping.offset = { 0.5f, 0 };
	limen::stl::vector<int32_t> ring;
	EXPECT_TRUE( limen::polymesh::inset( mesh, { faces[1] }, 0.25f, &ring ) );
	EXPECT_EQ( ring.size(), (size_t) 4 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( f, 10 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_NEAR( limen::polymesh::area( mesh, faces[1] ), 1.5f * 1.5f, 1.0e-5f );
	for ( const auto r : ring ) {
		EXPECT_TRUE( near( limen::polymesh::normal( mesh, r ), { 0, 1, 0 } ) );
		EXPECT_EQ( mesh.faces[r].mapping.offset.x, 0.5f );
	}
})

// a box's edge cut off: a face across it as wide as asked along both its faces, the box still closed and flat; two edges at one corner cannot be
TEST(PolyMesh_Bevel, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 2, 2, 2 } );
	const auto top = limen::polymesh::verticesOf( mesh, faces[1] );
	const int32_t edge = edgeBetween( mesh, top[0], top[1] ), across = edgeBetween( mesh, top[2], top[3] ), beside = edgeBetween( mesh, top[1], top[2] );
	const auto before = mesh;
	EXPECT_FALSE( limen::polymesh::bevel( mesh, { edge, beside }, 0.5f ) );
	EXPECT_TRUE( same( mesh, before ) );
	EXPECT_FALSE( limen::polymesh::bevel( mesh, { edge }, 2.5f ) ); // (wider than its faces)
	limen::stl::vector<int32_t> chamfers;
	EXPECT_TRUE( limen::polymesh::bevel( mesh, { edge, across }, 0.5f, &chamfers ) );
	EXPECT_EQ( chamfers.size(), (size_t) 2 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( e, 18 ); EXPECT_EQ( f, 8 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 1, 1, 1 } ) );
	for ( const auto c : chamfers ) EXPECT_NEAR( limen::polymesh::area( mesh, c ), 2.0f * std::sqrt( 0.5f ), 1.0e-5f );
	EXPECT_NEAR( limen::polymesh::area( mesh, faces[1] ), 2.0f * 1.0f, 1.0e-5f ); // (the top, narrowed by both)
})

// two boxes joined face to face by a bridge: one closed solid; faces of other counts of corners cannot be
TEST(PolyMesh_Bridge, {
	pod::PolyMesh mesh;
	const auto one = limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } ), two = limen::polymesh::box( mesh, { 2, 0, 0 }, { 3, 1, 1 } );
	// (a box's sides are +z, +x, -z, -x)
	limen::stl::vector<int32_t> sides;
	EXPECT_TRUE( limen::polymesh::bridge( mesh, one[3], two[5], &sides ) );
	EXPECT_EQ( sides.size(), (size_t) 4 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 16 ); EXPECT_EQ( f, 14 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 1.5f, 0.5f, 0.5f } ) );
	for ( const auto s : sides ) EXPECT_NEAR( limen::polymesh::area( mesh, s ), 1.0f, 1.0e-5f );
	pod::PolyMesh other;
	const auto box = limen::polymesh::box( other, { 0, 0, 0 }, { 1, 1, 1 } );
	const auto wedge = limen::polymesh::wedge( other, { 2, 0, 0 }, { 3, 1, 1 } );
	EXPECT_FALSE( limen::polymesh::bridge( other, box[3], wedge[0] ) );
})

// a lone face thickened into a box as thick as asked, behind it; a closed box's face is no surface's
TEST(PolyMesh_Thicken, {
	auto mesh = grid( 1 );
	limen::stl::vector<int32_t> added;
	EXPECT_TRUE( limen::polymesh::thicken( mesh, { 0 }, 0.5f, &added ) );
	EXPECT_EQ( added.size(), (size_t) 5 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 0.5f, -0.25f, -0.5f } ) );
	pod::PolyMesh box;
	const auto faces = limen::polymesh::box( box, { 0, 0, 0 }, { 1, 1, 1 } );
	EXPECT_FALSE( limen::polymesh::thicken( box, { faces[1] }, 0.5f ) );
})

// a box against a plane mirrored onto the other side of it, joined there (its face on the plane gone): one closed box twice as long, its image's texture
// the mirror image; mirrored in place, a box on the other side
TEST(PolyMesh_Mirror, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	EXPECT_TRUE( limen::polymesh::mirror( mesh, { 0, 0, 0 }, { 1, 0, 0 } ) );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( e, 20 ); EXPECT_EQ( f, 10 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 0, 0.5f, 0.5f } ) );
	// (a point on the top and its image show the same texel)
	int32_t image = -1;
	for ( size_t i = 0; i < mesh.faces.size(); ++i ) if ( !mesh.faces[i].gone && (int32_t) i != faces[1] && near( limen::polymesh::normal( mesh, (int32_t) i ), { 0, 1, 0 } ) ) image = (int32_t) i;
	EXPECT_GE( image, 0 );
	if ( image >= 0 ) {
		const auto a = limen::polymesh::uvOf( mesh.faces[faces[1]].mapping, { 0.25f, 1, 0.5f } ), b = limen::polymesh::uvOf( mesh.faces[image].mapping, { -0.25f, 1, 0.5f } );
		EXPECT_NEAR( a.x, b.x, 1.0e-5f ); EXPECT_NEAR( a.y, b.y, 1.0e-5f );
	}
	pod::PolyMesh moved;
	limen::polymesh::box( moved, { 1, 0, 0 }, { 2, 1, 1 } );
	EXPECT_TRUE( limen::polymesh::mirror( moved, { 0, 0, 0 }, { 1, 0, 0 }, false ) );
	EXPECT_EQ( problems( moved ), limen::stl::string() );
	EXPECT_TRUE( outward( moved, { -1.5f, 0.5f, 0.5f } ) );
})

// a quad cut into a grid of 2 by 3; a box's top cut 2 by 2 (its sides given the cuts' corners: closed still); a face of three cannot be
TEST(PolyMesh_QuadSlice, {
	auto mesh = grid( 1 );
	limen::stl::vector<int32_t> cells;
	EXPECT_TRUE( limen::polymesh::quadSlice( mesh, { 0 }, 2, 3, &cells ) );
	EXPECT_EQ( cells.size(), (size_t) 6 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 10 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( e, 17 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	for ( const auto c : cells ) EXPECT_NEAR( limen::polymesh::area( mesh, c ), 1.0f / 6.0f, 1.0e-5f );
	pod::PolyMesh box;
	const auto faces = limen::polymesh::box( box, { 0, 0, 0 }, { 1, 1, 1 } );
	EXPECT_TRUE( limen::polymesh::quadSlice( box, { faces[1] }, 2, 2 ) );
	EXPECT_EQ( limen::polymesh::count( box, v, e, f ), (size_t) 0 );
	EXPECT_EQ( f, 9 );
	EXPECT_EQ( problems( box ), limen::stl::string() );
	pod::PolyMesh wedge;
	const auto w = limen::polymesh::wedge( wedge, { 0, 0, 0 }, { 1, 1, 1 } );
	EXPECT_FALSE( limen::polymesh::quadSlice( wedge, { w[0] }, 2, 2 ) );
})

// walls along an open path (an L): closed, each face out of it, as thick and as high as asked; round a closed one (a square room's): a ring, closed
TEST(PolyMesh_Walls, {
	pod::PolyMesh open;
	const auto faces = limen::polymesh::walls( open, { { 0, 0, 0 }, { 4, 0, 0 }, { 4, 0, -4 } }, false, 0.5f, 3.0f );
	EXPECT_EQ( faces.size(), (size_t) 10 );
	for ( const auto f : faces ) EXPECT_GE( f, 0 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( open, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 12 ); EXPECT_EQ( f, 10 );
	EXPECT_EQ( problems( open ), limen::stl::string() );
	float area = 0;
	EXPECT_TRUE( drawnAsItIs( open, area ) );
	// (its tops: the L's two arms, mitred at the corner: 4.25 x 0.5 and 3.75 x 0.5, less nothing; their area along the path's middle, 8 x 0.5)
	float top = 0;
	for ( const auto face : faces ) if ( near( limen::polymesh::normal( open, face ), { 0, 1, 0 } ) ) top += limen::polymesh::area( open, face );
	EXPECT_NEAR( top, 8.0f * 0.5f, 1.0e-4f );
	pod::PolyMesh ring;
	const auto round = limen::polymesh::walls( ring, { { -2, 0, 2 }, { 2, 0, 2 }, { 2, 0, -2 }, { -2, 0, -2 } }, true, 0.5f, 3.0f );
	EXPECT_EQ( round.size(), (size_t) 16 );
	EXPECT_EQ( limen::polymesh::count( ring, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 16 ); EXPECT_EQ( e, 32 ); EXPECT_EQ( f, 16 );
	EXPECT_EQ( problems( ring ), limen::stl::string() );
	EXPECT_TRUE( drawnAsItIs( ring, area ) );
})

// two boxes joined into one, one less the other (a hole through it: a ring, its faces round the hole in pieces), and what both are of: closed, each face out of it,
// as much surface as they should have; their pieces joined again where they lie flat together
TEST(PolyMesh_Boolean, {
	int32_t v, e, f;
	float area = 0;
	pod::PolyMesh one, two;
	limen::polymesh::box( one, { 0, 0, 0 }, { 2, 2, 2 } );
	limen::polymesh::box( two, { 1, 0, 0 }, { 3, 2, 2 } );
	auto both = one;
	EXPECT_TRUE( limen::polymesh::boolean( both, two, limen::polymesh::UNION ) );
	EXPECT_EQ( limen::polymesh::count( both, v, e, f ), (size_t) 0 );
	EXPECT_EQ( problems( both ), limen::stl::string() );
	EXPECT_TRUE( drawnAsItIs( both, area ) );
	EXPECT_NEAR( area, 32.0f, 1.0e-3f );
	EXPECT_EQ( f, 6 ); EXPECT_EQ( v, 8 );
	EXPECT_TRUE( outward( both, { 1.5f, 1, 1 } ) );

	auto common = one;
	EXPECT_TRUE( limen::polymesh::boolean( common, two, limen::polymesh::INTERSECT ) );
	EXPECT_EQ( limen::polymesh::count( common, v, e, f ), (size_t) 0 );
	EXPECT_EQ( problems( common ), limen::stl::string() );
	EXPECT_TRUE( drawnAsItIs( common, area ) );
	EXPECT_NEAR( area, 16.0f, 1.0e-3f );
	EXPECT_EQ( f, 6 );

	pod::PolyMesh drill;
	limen::polymesh::box( drill, { 0.5f, 0.5f, -1 }, { 1.5f, 1.5f, 3 } );
	auto ring = one;
	EXPECT_TRUE( limen::polymesh::boolean( ring, drill, limen::polymesh::SUBTRACT ) );
	EXPECT_EQ( limen::polymesh::count( ring, v, e, f ), (size_t) 0 );
	EXPECT_EQ( problems( ring ), limen::stl::string() );
	EXPECT_TRUE( drawnAsItIs( ring, area ) );
	EXPECT_NEAR( area, 24.0f - 2.0f + 8.0f, 1.0e-3f );
	EXPECT_EQ( v - e + f, 0 ); // (a ring's)
	EXPECT_FALSE( limen::polymesh::boolean( ring, drill, 7 ) );

	// (a corner notched: its three faces there each one L again, the others whole again (cut by the notch's planes into pieces sharing a bent run of edges))
	pod::PolyMesh corner;
	limen::polymesh::box( corner, { 1, 1, 1 }, { 3, 3, 3 } );
	auto notched = one;
	EXPECT_TRUE( limen::polymesh::boolean( notched, corner, limen::polymesh::SUBTRACT ) );
	EXPECT_EQ( limen::polymesh::count( notched, v, e, f ), (size_t) 0 );
	EXPECT_EQ( problems( notched ), limen::stl::string() );
	EXPECT_EQ( f, 9 ); EXPECT_EQ( v, 14 );
})

// two faces sharing a run of edges (an L and the square in its corner: a bent run) joined into one; faces sharing none, or two runs, cannot be
TEST(PolyMesh_Combine, {
	auto mesh = grid( 2 );
	// (faces 0, 1, 2 joined into an L first, then the L and face 3 across their bent run)
	EXPECT_TRUE( limen::polymesh::combine( mesh, 0, 1 ) );
	EXPECT_TRUE( limen::polymesh::combine( mesh, 0, 2 ) );
	EXPECT_EQ( limen::polymesh::verticesOf( mesh, 0 ).size(), (size_t) 8 );
	EXPECT_TRUE( limen::polymesh::combine( mesh, 0, 3 ) );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 8 );
	EXPECT_EQ( f, 1 ); EXPECT_EQ( v, 8 ); // (the middle gone; the sides' middles stay, on its edge)
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_NEAR( limen::polymesh::area( mesh, 0 ), 4.0f, 1.0e-5f );
	auto apart = grid( 2 );
	EXPECT_FALSE( limen::polymesh::combine( apart, 0, 3 ) ); // (a corner only)
})

// a face's texture fitted once over it, put against each of its edges and its middle; along the face; carried round a box's edge onto the next face (the same
// along the edge); turned a quarter about its normal
TEST(PolyMesh_Texture, {
	pod::PolyMesh mesh;
	const auto faces = limen::polymesh::box( mesh, { 0, 0, 0 }, { 2, 3, 4 } );
	const int32_t side = faces[2]; // (+z: 2 wide, 3 high)
	const auto extent = [&]( int32_t face, pod::Vector2f& lo, pod::Vector2f& hi ) {
		lo = { INFINITY, INFINITY }; hi = { -INFINITY, -INFINITY };
		for ( const auto v : limen::polymesh::verticesOf( mesh, face ) ) { const auto uv = limen::polymesh::uvOf( mesh.faces[face].mapping, mesh.vertices[v].position ); lo = { std::min( lo.x, uv.x ), std::min( lo.y, uv.y ) }; hi = { std::max( hi.x, uv.x ), std::max( hi.y, uv.y ) }; }
	};
	pod::Vector2f lo, hi;
	EXPECT_TRUE( limen::polymesh::justify( mesh, side, limen::polymesh::FIT ) );
	extent( side, lo, hi );
	EXPECT_NEAR( lo.x, 0.0f, 1.0e-5f ); EXPECT_NEAR( lo.y, 0.0f, 1.0e-5f ); EXPECT_NEAR( hi.x, 1.0f, 1.0e-5f ); EXPECT_NEAR( hi.y, 1.0f, 1.0e-5f );
	EXPECT_NEAR( std::fabs( mesh.faces[side].mapping.scale.x ), 2.0f, 1.0e-5f ); EXPECT_NEAR( std::fabs( mesh.faces[side].mapping.scale.y ), 3.0f, 1.0e-5f );
	mesh.faces[side].mapping.scale = { 1, 1 };
	EXPECT_TRUE( limen::polymesh::justify( mesh, side, limen::polymesh::RIGHT ) ); extent( side, lo, hi ); EXPECT_NEAR( hi.x, 1.0f, 1.0e-5f );
	EXPECT_TRUE( limen::polymesh::justify( mesh, side, limen::polymesh::TOP ) ); extent( side, lo, hi ); EXPECT_NEAR( lo.y, 0.0f, 1.0e-5f );
	EXPECT_TRUE( limen::polymesh::justify( mesh, side, limen::polymesh::CENTER ) ); extent( side, lo, hi ); EXPECT_NEAR( ( lo.x + hi.x ) * 0.5f, 0.5f, 1.0e-5f ); EXPECT_NEAR( ( lo.y + hi.y ) * 0.5f, 0.5f, 1.0e-5f );

	EXPECT_TRUE( limen::polymesh::alignToFace( mesh, side ) );
	const auto& m = mesh.faces[side].mapping;
	EXPECT_NEAR( limen::vector::dot( m.u, limen::polymesh::normal( mesh, side ) ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limen::vector::dot( m.v, limen::polymesh::normal( mesh, side ) ), 0.0f, 1.0e-5f );
	const auto first = limen::polymesh::uvOf( m, mesh.vertices[limen::polymesh::verticesOf( mesh, side )[0]].position );
	EXPECT_NEAR( first.x, 0.0f, 1.0e-5f ); EXPECT_NEAR( first.y, 0.0f, 1.0e-5f );

	// (round the edge from the +z side onto the +x side: the same at the edge's ends, and u on round the corner)
	const int32_t next = faces[3];
	mesh.faces[side].mapping = limen::polymesh::mappingOf( { 0, 0, 1 } );
	mesh.faces[side].mapping.offset = { 0.3f, 0.1f };
	EXPECT_TRUE( limen::polymesh::wrap( mesh, side, next ) );
	for ( const auto v : limen::polymesh::verticesOf( mesh, next ) ) {
		const auto& p = mesh.vertices[v].position;
		if ( std::fabs( p.z - 4.0f ) > 1.0e-5f ) continue; // (on the edge they share)
		const auto a = limen::polymesh::uvOf( mesh.faces[side].mapping, p ), b = limen::polymesh::uvOf( mesh.faces[next].mapping, p );
		EXPECT_NEAR( a.x, b.x, 1.0e-5f ); EXPECT_NEAR( a.y, b.y, 1.0e-5f );
	}
	EXPECT_NEAR( limen::polymesh::uvOf( mesh.faces[next].mapping, { 2, 0, 3 } ).x - limen::polymesh::uvOf( mesh.faces[next].mapping, { 2, 0, 4 } ).x, 1.0f, 1.0e-5f ); // (a metre on round the corner, a repeat on)
	EXPECT_FALSE( limen::polymesh::wrap( mesh, faces[0], faces[1] ) ); // (no edge between them)

	auto turned = limen::polymesh::mappingOf( { 0, 1, 0 } );
	limen::polymesh::turn( turned, { 0, 1, 0 }, 90 );
	EXPECT_TRUE( near( turned.u, { 0, 0, -1 } ) );
})

// a vertex's paint: kept in its bytes and its JSON (a file from before it read as none), drawn at each corner of it, between two where an edge is cut, the
// middle of those merged
TEST(PolyMesh_Paint, {
	pod::PolyMesh mesh;
	limen::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	mesh.vertices[0].paint = 1.0f; mesh.vertices[1].paint = 0.5f;
	limen::stl::writer w;
	limen::polymesh::toStream( mesh, w );
	const auto bytes = w.data();
	pod::PolyMesh back;
	limen::stl::reader r( bytes.data(), bytes.size() );
	EXPECT_TRUE( limen::polymesh::fromStream( r, back ) );
	EXPECT_EQ( back.vertices[0].paint, 1.0f ); EXPECT_EQ( back.vertices[1].paint, 0.5f ); EXPECT_EQ( back.vertices[2].paint, 0.0f );
	pod::PolyMesh fromJson;
	EXPECT_TRUE( limen::polymesh::decode( limen::polymesh::encode( mesh ), fromJson ) );
	EXPECT_EQ( fromJson.vertices[1].paint, 0.5f );
	// (as version 1 wrote it: no paint after each vertex)
	limen::stl::vector<uint8_t> old( bytes.begin(), bytes.begin() + 9 );
	old[4] = 1; old[5] = 0;
	const size_t count = bytes[8];
	for ( size_t v = 0; v < count; ++v ) old.insert( old.end(), bytes.begin() + 9 + v * 16, bytes.begin() + 9 + v * 16 + 12 );
	old.insert( old.end(), bytes.begin() + 9 + count * 16, bytes.end() );
	pod::PolyMesh older;
	limen::stl::reader o( old.data(), old.size() );
	EXPECT_TRUE( limen::polymesh::fromStream( o, older ) );
	EXPECT_EQ( older.vertices.size(), mesh.vertices.size() );
	EXPECT_EQ( older.vertices[0].paint, 0.0f );
	EXPECT_EQ( older.faces.size(), mesh.faces.size() );

	pod::PolyMesh::Triangles triangles;
	limen::polymesh::triangulate( mesh, triangles );
	bool painted = false;
	for ( const auto& v : triangles.vertices ) painted |= v.paint == 1.0f && near( v.position, mesh.vertices[0].position );
	EXPECT_TRUE( painted );
	const int32_t edge = edgeBetween( mesh, 0, 1 );
	const int32_t cut = limen::polymesh::split( mesh, edge, 0.5f );
	EXPECT_NEAR( mesh.vertices[cut].paint, 0.75f, 1.0e-5f );
	const int32_t one = limen::polymesh::merge( mesh, { 0, cut } );
	EXPECT_NEAR( mesh.vertices[one].paint, 0.875f, 1.0e-5f );
})

// a cube's twelve triangles (each corner its own, as a model's are: their UVs a repeat a face) turned into a mesh: its corners merged, its faces joined two triangles a
// face, closed, each corner's coordinates as the model had them; a triangle of no area, and one a third on an edge, left out
TEST(PolyMesh_FromTriangles, {
	pod::PolyMesh box;
	limen::polymesh::box( box, { 0, 0, 0 }, { 2, 2, 2 } );
	limen::stl::vector<pod::Vector3f> positions;
	limen::stl::vector<pod::Vector2f> uvs;
	limen::stl::vector<int32_t> materials;
	for ( size_t f = 0; f < box.faces.size(); ++f ) {
		const auto corners = limen::polymesh::verticesOf( box, (int32_t) f );
		const pod::Vector2f square[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		for ( const auto& [ i, j, k ] : { std::tuple<int, int, int>{ 0, 1, 2 }, { 0, 2, 3 } } ) {
			for ( const int c : { i, j, k } ) { positions.emplace_back( box.vertices[corners[c]].position ); uvs.emplace_back( square[c] ); }
			materials.emplace_back( (int32_t) f % 2 );
		}
	}
	pod::PolyMesh mesh;
	mesh.materials = { "a", "b" };
	EXPECT_EQ( limen::polymesh::fromTriangles( mesh, positions, uvs, materials ), (size_t) 0 );
	int32_t v, e, f;
	EXPECT_EQ( limen::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), limen::stl::string() );
	EXPECT_TRUE( outward( mesh, { 1, 1, 1 } ) );
	// (a face's corners: at the texture's corners, a repeat over the face)
	for ( size_t face = 0; face < mesh.faces.size(); ++face ) {
		pod::Vector2f lo = { INFINITY, INFINITY }, hi = { -INFINITY, -INFINITY };
		for ( const auto c : limen::polymesh::verticesOf( mesh, (int32_t) face ) ) { const auto uv = limen::polymesh::uvOf( mesh.faces[face].mapping, mesh.vertices[c].position ); lo = { std::min( lo.x, uv.x ), std::min( lo.y, uv.y ) }; hi = { std::max( hi.x, uv.x ), std::max( hi.y, uv.y ) }; }
		EXPECT_NEAR( lo.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( lo.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( hi.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( hi.y, 1.0f, 1.0e-4f );
	}
	positions.insert( positions.end(), { { 0, 0, 0 }, { 1, 0, 0 }, { 2, 0, 0 } } ); // (no area)
	uvs.insert( uvs.end(), { { 0, 0 }, { 0, 0 }, { 0, 0 } } );
	positions.insert( positions.end(), { positions[0], positions[1], { 5, 5, 5 } } ); // (on an edge two have)
	uvs.insert( uvs.end(), { { 0, 0 }, { 0, 0 }, { 0, 0 } } );
	pod::PolyMesh more;
	EXPECT_EQ( limen::polymesh::fromTriangles( more, positions, uvs, materials ), (size_t) 2 );
})
