#include <uf/utils/math/matrix.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/tests/tests.h>

// a matrix over a list of vertices, weighted into what is there, is what each vertex's own multiply gives (`test Math`)
TEST(Math_ATransformWeightedIsEachVertexsMultiplyWeighted, {
	const pod::Matrix4f matrix = uf::matrix::multiply( uf::matrix::translate( uf::matrix::identity(), pod::Vector3f{ 1, -2, 3 } ), uf::quaternion::matrix( uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 0.7f ) ) );
	const pod::Vector3f positions[4] = { { 1, 2, 3 }, { -4, 0.5f, 2 }, { 0, 0, 0 }, { 10, -3, 7 } };
	const uint32_t vertices[3] = { 3, 0, 1 };
	const float weights[3] = { 0.25f, 1.0f, 0.5f };
	pod::Vector3f out[4] = { { 1, 1, 1 }, {}, {}, {} };
	uf::matrix::transformWeighted( matrix, positions, vertices, weights, 3, out );
	for ( size_t i = 0; i < 3; ++i ) {
		const auto v = vertices[i];
		const pod::Vector3f expected = ( v == 0 ? pod::Vector3f{ 1, 1, 1 } : pod::Vector3f{} ) + uf::matrix::multiply( matrix, positions[v], 1.0f ) * weights[i];
		EXPECT_NEAR( out[v].x, expected.x, 1.0e-4f ); EXPECT_NEAR( out[v].y, expected.y, 1.0e-4f ); EXPECT_NEAR( out[v].z, expected.z, 1.0e-4f );
	}
	EXPECT_NEAR( out[2].x, 0.0f, 1.0e-6f ); // (what is not listed is not touched)
	// a direction takes the turn only, not the move
	pod::Vector3f turned[4] = {};
	uf::matrix::transformWeighted( matrix, positions, vertices, weights, 3, turned, 0.0f );
	for ( size_t i = 0; i < 3; ++i ) {
		const auto v = vertices[i];
		const pod::Vector3f expected = uf::matrix::multiply( matrix, positions[v], 0.0f ) * weights[i];
		EXPECT_NEAR( turned[v].x, expected.x, 1.0e-4f ); EXPECT_NEAR( turned[v].y, expected.y, 1.0e-4f ); EXPECT_NEAR( turned[v].z, expected.z, 1.0e-4f );
	}
})

// a comparison holds when it holds for every component, of a Vector2/3 as of a Vector4 (SSE's padding lane once turned < and > false)
TEST(Math_AComparisonOfVectorsIsEachComponents, {
	const pod::Vector3f lo{ 0, 0, 0 }, hi{ 1, 1, 1 }, mixed{ 0, 2, 0 };
	EXPECT_TRUE( lo < hi ); EXPECT_TRUE( hi > lo ); EXPECT_FALSE( mixed < hi ); EXPECT_FALSE( hi > mixed );
	EXPECT_TRUE( hi > 0.5f ); EXPECT_TRUE( lo < 0.5f ); EXPECT_TRUE( hi >= 1.0f ); EXPECT_FALSE( lo >= 1.0f ); EXPECT_TRUE( lo <= -0.0f ); EXPECT_FALSE( hi <= -1.0f );
	EXPECT_TRUE( (pod::Vector2f{ 0, 0 } < pod::Vector2f{ 1, 1 }) );
	EXPECT_TRUE( (pod::Vector4f{ 0, 0, 0, 0 } < pod::Vector4f{ 1, 1, 1, 1 }) ); EXPECT_FALSE( (pod::Vector4f{ 0, 0, 0, 2 } < pod::Vector4f{ 1, 1, 1, 1 }) );
	EXPECT_TRUE( (pod::Vector3i{ -1, 0, 1 } > -2) ); EXPECT_FALSE( (pod::Vector3i{ -1, 0, 1 } > 0) );
})

// a 4x4 transposed is its rows as columns, and equals is within its epsilon
TEST(Math_AMatrix4TransposedAndCompared, {
	pod::Matrix4f m; for ( size_t i = 0; i < 16; ++i ) m[i] = float( i ) * 0.5f - 3.0f;
	const pod::Matrix4f t = uf::matrix::transpose( m );
	for ( size_t r = 0; r < 4; ++r ) for ( size_t c = 0; c < 4; ++c ) EXPECT_EQ( t(c, r), m(r, c) );
	pod::Matrix4f near = m; near[5] += 1.0e-4f;
	EXPECT_TRUE( uf::matrix::equals( m, near, 1.0e-3f ) ); EXPECT_FALSE( uf::matrix::equals( m, near, 1.0e-5f ) );
})

// a unit quaternion turns a vector as its matrix does, and a zeroed one (a component nobody set) leaves it as it is
TEST(Math_AQuaternionRotatesAsItsMatrixAndAZeroedOneLeavesAVector, {
	const pod::Vector3f v{ 1.5f, -2.0f, 0.25f };
	const auto q = uf::quaternion::axisAngle( uf::vector::normalize( pod::Vector3f{ 0.3f, 1.0f, -0.5f } ), 0.9f );
	const pod::Vector3f byQuaternion = uf::quaternion::rotate( q, v ), byMatrix = uf::matrix::multiply( uf::quaternion::matrix( q ), v, 0.0f );
	EXPECT_NEAR( byQuaternion.x, byMatrix.x, 1.0e-4f ); EXPECT_NEAR( byQuaternion.y, byMatrix.y, 1.0e-4f ); EXPECT_NEAR( byQuaternion.z, byMatrix.z, 1.0e-4f );
	const pod::Vector3f byZero = uf::quaternion::rotate( pod::Quaternion<>{ 0, 0, 0, 0 }, v );
	EXPECT_EQ( byZero.x, v.x ); EXPECT_EQ( byZero.y, v.y ); EXPECT_EQ( byZero.z, v.z );
})
