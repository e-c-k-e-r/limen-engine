#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/utils/mesh/skinning.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	// a skinned mesh of `count` vertices: positions over tens of metres, UVs tiled past 1, STs in 0-1, four joints of 40 and weights summing to 1
	limen::Mesh skinnedOf( size_t count, uint32_t indexBase = 0 ) {
		limen::Mesh mesh;
		mesh.bind<limen::graph::mesh::Skinned, uint32_t>();
		limen::stl::vector<limen::graph::mesh::Skinned> vertices( count );
		for ( size_t i = 0; i < count; ++i ) {
			auto& v = vertices[i];
			const float t = (float) i / (float) count;
			v.position = { -50.0f + 120.0f * t, std::sin( t * 9.0f ) * 7.0f, 3.0f + std::cos( t * 5.0f ) * 20.0f };
			v.uv = { -3.0f + 15.0f * t, std::fmod( t * 37.0f, 9.0f ) };
			v.st = { t, 1.0f - t };
			v.normal = { 0, 1, 0 };
			v.joints = { (uint16_t) ( i % 40 ), (uint16_t) ( ( i * 7 ) % 40 ), (uint16_t) ( ( i * 13 ) % 40 ), 39 };
			const float a = 0.1f + 0.8f * t, b = ( 1.0f - a ) * 0.7f;
			v.weights = { a, b, ( 1.0f - a - b ) * 0.5f, ( 1.0f - a - b ) * 0.5f };
		}
		mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
		limen::stl::vector<uint32_t> indices;
		for ( size_t i = 0; i + 2 < count; ++i ) { indices.emplace_back( indexBase + (uint32_t) i ); indices.emplace_back( indexBase + (uint32_t) i + 1 ); indices.emplace_back( indexBase + (uint32_t) i + 2 ); }
		mesh.insertIndices<uint32_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}
}

// a minified mesh keeps what draws it (positions, UVs, STs as 16-bit integers over their range, a skin's joints and weights as bytes, 16-bit indices) and
// reads back as it was, to half a step of its range
TEST(Mesh_MinifiedReadsBackAsItWasToHalfAStep, {
	const limen::Mesh whole = skinnedOf( 500 );
	limen::Mesh minified = whole.copy();
	minified.minify();
	EXPECT_EQ( minified.buffer_views.size(), (size_t) 1 );
	if ( minified.buffer_views.size() != 1 || whole.buffer_views.size() != 1 ) return;
	const auto& from = whole.buffer_views.front();
	const auto& to = minified.buffer_views.front();
	EXPECT_FALSE( to.has( "normal" ) );
	EXPECT_FALSE( to.has( "tangent" ) );
	EXPECT_EQ( to["position"].type(), limen::renderer::enums::Type::SHORT );
	EXPECT_TRUE( to["position"].attribute.descriptor.quantized() );
	EXPECT_EQ( to["uv"].type(), limen::renderer::enums::Type::SHORT );
	EXPECT_EQ( to["joints"].type(), limen::renderer::enums::Type::UBYTE );
	EXPECT_EQ( to["weights"].type(), limen::renderer::enums::Type::UBYTE );
	EXPECT_EQ( to["index"].stride(), sizeof( uint16_t ) );
	// (positions over 120 m: a step of 120 / 65534 m)
	const float positionStep = 120.0f / 65534.0f, uvStep = 15.0f / 65534.0f;
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const auto p = limen::mesh::fetchVertexAttribute<pod::Vector3f>( from, from["position"], i ), q = limen::mesh::fetchVertexAttribute<pod::Vector3f>( to, to["position"], i );
		EXPECT_NEAR( p.x, q.x, positionStep * 0.51f );
		EXPECT_NEAR( p.y, q.y, positionStep * 0.51f );
		EXPECT_NEAR( p.z, q.z, positionStep * 0.51f );
		const auto u = limen::mesh::fetchVertexAttribute<pod::Vector2f>( from, from["uv"], i ), w = limen::mesh::fetchVertexAttribute<pod::Vector2f>( to, to["uv"], i );
		EXPECT_NEAR( u.x, w.x, uvStep * 0.51f );
		EXPECT_NEAR( u.y, w.y, uvStep * 0.51f );
		const auto s = limen::mesh::fetchVertexAttribute<pod::Vector2f>( from, from["st"], i ), t = limen::mesh::fetchVertexAttribute<pod::Vector2f>( to, to["st"], i );
		EXPECT_NEAR( s.x, t.x, 1.0f / 65534.0f );
		const auto j = limen::mesh::fetchVertexAttribute<pod::Vector4us>( from, from["joints"], i ), k = limen::mesh::fetchVertexAttribute<pod::Vector4us>( to, to["joints"], i );
		for ( int c = 0; c < 4; ++c ) EXPECT_EQ( j[c], k[c] );
		const auto a = limen::mesh::fetchVertexAttribute<pod::Vector4f>( from, from["weights"], i ), b = limen::mesh::fetchVertexAttribute<pod::Vector4f>( to, to["weights"], i );
		float sum = 0;
		for ( int c = 0; c < 4; ++c ) { EXPECT_NEAR( a[c], b[c], 1.0f / 255.0f ); sum += b[c]; }
		EXPECT_NEAR( sum, 1.0f, 1.0e-5f );
	}
	for ( size_t t = 0; t < whole.index.count; ++t ) EXPECT_EQ( limen::mesh::fetchIndex( from, from["index"], t ), limen::mesh::fetchIndex( to, to["index"], t ) );
})

// indices past 16 bits stay 32-bit (all ones of 16 bits ends a strip)
TEST(Mesh_IndicesPastSixteenBitsStayWide, {
	limen::Mesh mesh = skinnedOf( 8, 0xFFFF - 4 );
	mesh.narrowIndices();
	EXPECT_EQ( mesh.index.attributes.front().descriptor.size, sizeof( uint32_t ) );
	limen::Mesh narrow = skinnedOf( 8, 0xFFFF - 10 );
	narrow.narrowIndices();
	EXPECT_EQ( narrow.index.attributes.front().descriptor.size, sizeof( uint16_t ) );
})

// a minified mesh that keeps its normals keeps them octahedral, in two bytes, within a couple of degrees
TEST(Mesh_MinifiedNormalsAreOctahedralToACoupleOfDegrees, {
	limen::Mesh whole = skinnedOf( 200 );
	auto& view = whole.buffer_views.front();
	auto* normals = (pod::Vector3f*) const_cast<void*>( view["normal"].data() );
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const float a = i * 0.731f, b = i * 0.377f;
		normals[i] = { std::cos( a ) * std::sin( b ), std::cos( b ), std::sin( a ) * std::sin( b ) };
	}
	limen::Mesh minified = whole.copy();
	minified.minify( { .normals = true } );
	const auto& from = whole.buffer_views.front();
	const auto& to = minified.buffer_views.front();
	EXPECT_TRUE( to.has( "normal" ) );
	if ( !to.has( "normal" ) ) return;
	EXPECT_EQ( to["normal"].attribute.descriptor.size, (size_t) 2 );
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const auto n = limen::mesh::fetchVertexAttribute<pod::Vector3f>( from, from["normal"], i ), m = limen::mesh::fetchVertexAttribute<pod::Vector3f>( to, to["normal"], i );
		EXPECT_NEAR( limen::vector::norm( m ), 1.0f, 1.0e-4f );
		EXPECT_GT( limen::vector::dot( n, m ), std::cos( 2.0f * 3.14159265f / 180.0f ) );
	}
})

// a skin's bounds hold each of its vertices as its joints move them (turned, scaled, moved), worked out from the joints alone; none for weights that do
// not sum to one
TEST(Skin_BoundsHoldWhatItsJointsMove, {
	limen::Mesh mesh = skinnedOf( 300 );
	const limen::Mesh::Attribute* position = NULL, * joints = NULL, * weights = NULL;
	for ( const auto& attribute : mesh.vertex.attributes ) {
		if ( attribute.descriptor.name == "position" ) position = &attribute;
		else if ( attribute.descriptor.name == "joints" ) joints = &attribute;
		else if ( attribute.descriptor.name == "weights" ) weights = &attribute;
	}
	EXPECT_TRUE( position && joints && weights );
	if ( !position || !joints || !weights ) return;
	pod::DrawCommand command = {};
	command.vertices = (uint32_t) mesh.vertex.count;
	limen::mesh::Skin skin;
	skin.prepare( *position, *joints, *weights, &command, 1, mesh.vertex.count );
	limen::stl::vector<pod::Matrix4f> matrices( 40 );
	limen::stl::vector<pod::Vector3f> out( mesh.vertex.count );
	for ( int pose = 0; pose < 4; ++pose ) {
		for ( size_t j = 0; j < matrices.size(); ++j ) {
			const float a = 0.37f * j + pose, s = 0.5f + 0.05f * ( ( j + pose ) % 9 );
			auto& m = matrices[j] = limen::quaternion::matrix( limen::quaternion::axisAngle( limen::vector::normalize( pod::Vector3f{ std::sin( a ), 1.0f, std::cos( 2 * a ) } ), a ) );
			for ( int c = 0; c < 12; ++c ) m[c] *= s;
			m[12] = 3.0f * std::sin( a * 3 ); m[13] = pose - 2.0f; m[14] = 10.0f * std::cos( a );
		}
		skin.apply( 0, matrices.data(), matrices.size(), 0, out.data(), out.size() );
		pod::Vector3f min, max;
		EXPECT_TRUE( skin.bounds( 0, matrices.data(), matrices.size(), 0, min, max ) );
		size_t outside = 0;
		for ( const auto& p : out ) outside += p.x < min.x || p.y < min.y || p.z < min.z || p.x > max.x || p.y > max.y || p.z > max.z;
		EXPECT_EQ( outside, (size_t) 0 );
		EXPECT_FALSE( skin.bounds( 0, matrices.data(), 20, 0, min, max ) ); // (joints past the ones given)
	}
	// (one vertex's weights not summing to one)
	( (float*) ( (uint8_t*) weights->pointer + weights->stride * 7 ) )[0] += 0.25f;
	limen::mesh::Skin off;
	off.prepare( *position, *joints, *weights, &command, 1, mesh.vertex.count );
	pod::Vector3f min, max;
	EXPECT_FALSE( off.bounds( 0, matrices.data(), matrices.size(), 0, min, max ) );
})

// a skin applied is each vertex's joints' matrices over it, weighted and summed in its joints' order (its normal by their turns), as the mesh's attributes
// say: one with no weight is where it is, a joint past those given moves nothing, each draw writes its own vertices
TEST(Skin_AppliedIsEachVertexsJointsWeighted, {
	limen::Mesh mesh = skinnedOf( 300 );
	const limen::Mesh::Attribute* position = NULL, * joints = NULL, * weights = NULL, * normal = NULL;
	for ( const auto& attribute : mesh.vertex.attributes ) {
		if ( attribute.descriptor.name == "position" ) position = &attribute;
		else if ( attribute.descriptor.name == "joints" ) joints = &attribute;
		else if ( attribute.descriptor.name == "weights" ) weights = &attribute;
		else if ( attribute.descriptor.name == "normal" ) normal = &attribute;
	}
	EXPECT_TRUE( position && joints && weights && normal );
	if ( !position || !joints || !weights || !normal ) return;
	const auto& view = mesh.buffer_views.front();
	auto* normals = (pod::Vector3f*) const_cast<void*>( view["normal"].data() );
	for ( size_t i = 0; i < mesh.vertex.count; ++i ) {
		const float a = i * 0.731f, b = i * 0.377f;
		normals[i] = { std::cos( a ) * std::sin( b ), std::cos( b ), std::sin( a ) * std::sin( b ) };
		// (every 37th none, every 11th one joint alone)
		float* w = (float*) ( (uint8_t*) weights->pointer + weights->stride * i );
		if ( i % 37 == 5 ) w[0] = w[1] = w[2] = w[3] = 0.0f;
		else if ( i % 11 == 3 ) { w[0] = w[1] = w[3] = 0.0f; w[2] = 1.0f; }
	}
	pod::DrawCommand commands[2] = {};
	commands[0].vertices = 120;
	commands[1].vertexID = 120; commands[1].vertices = (uint32_t) mesh.vertex.count - 120;
	limen::mesh::Skin skin;
	skin.prepare( *position, *joints, *weights, commands, 2, mesh.vertex.count, normal );
	// (two instances' joints, the second's at 40)
	limen::stl::vector<pod::Matrix4f> matrices( 80 );
	for ( size_t j = 0; j < matrices.size(); ++j ) {
		const float a = 0.37f * j, s = 0.5f + 0.05f * ( j % 9 );
		auto& m = matrices[j] = limen::quaternion::matrix( limen::quaternion::axisAngle( limen::vector::normalize( pod::Vector3f{ std::sin( a ), 1.0f, std::cos( 2 * a ) } ), a ) );
		for ( int c = 0; c < 12; ++c ) m[c] *= s;
		m[12] = 3.0f * std::sin( a * 3 ); m[13] = 1.0f - 0.1f * j; m[14] = 10.0f * std::cos( a );
	}
	for ( const size_t given : { (size_t) 80, (size_t) 70 } ) { // (70: the second instance's joints 30 to 39 not given)
		limen::stl::vector<pod::Vector3f> out( mesh.vertex.count ), turned( mesh.vertex.count );
		for ( size_t d = 0; d < 2; ++d ) skin.apply( d, matrices.data(), given, 40, out.data(), out.size(), turned.data() );
		size_t wrong = 0;
		for ( size_t v = 0; v < mesh.vertex.count; ++v ) {
			const auto j = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, view["joints"], v );
			const auto w = limen::mesh::fetchVertexAttribute<pod::Vector4f>( view, view["weights"], v );
			const auto p = limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, view["position"], v );
			int order[4] = { 0, 1, 2, 3 };
			std::stable_sort( order, order + 4, [&]( int a, int b ) { return j[a] < j[b]; } );
			pod::Vector3f expected = {}, expectedNormal = {};
			bool moved = false;
			for ( int k : order ) {
				if ( w[k] == 0.0f ) continue;
				moved = true;
				if ( 40 + j[k] >= given ) continue;
				const auto& m = matrices[40 + j[k]];
				expected += limen::matrix::multiply( m, p, 1.0f ) * w[k];
				expectedNormal += limen::matrix::multiply( m, normals[v], 0.0f ) * w[k];
			}
			if ( !moved ) { expected = p; expectedNormal = normals[v]; }
			for ( int c = 0; c < 3; ++c ) {
				wrong += std::fabs( out[v][c] - expected[c] ) > 1.0e-5f * ( 1.0f + std::fabs( expected[c] ) );
				wrong += std::fabs( turned[v][c] - expectedNormal[c] ) > 1.0e-5f * ( 1.0f + std::fabs( expectedNormal[c] ) );
			}
		}
		EXPECT_EQ( wrong, (size_t) 0 );
	}
})

// a draw command or index given by its address is what is there, not the address's own bytes (the value templates take no pointers)
TEST(Mesh_AnInsertGivenAnAddressTakesWhatIsThere, {
	limen::Mesh mesh;
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<pod::Vertex_3F, uint32_t>();
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	mesh.insertIndirect( &command );
	const uint32_t index = 3;
	mesh.insertIndex( &index );
	mesh.updateDescriptor();
	EXPECT_EQ( mesh.indirect.count, size_t(1) );
	EXPECT_EQ( mesh.index.count, size_t(1) );
	const auto& stored = ( (const pod::DrawCommand*) mesh.indirect.attributes.front().pointer )[0];
	EXPECT_EQ( stored.indices, 6u );
	EXPECT_EQ( stored.instances, 1u );
	EXPECT_EQ( stored.vertices, 4u );
	EXPECT_EQ( ( (const uint32_t*) mesh.index.attributes.front().pointer )[0], 3u );
})
