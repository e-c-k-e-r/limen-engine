#include <limen/utils/math/matrix.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/random.h>
#include <limen/utils/tests/tests.h>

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
	const pod::Matrix4f t = limen::matrix::transpose( m );
	for ( size_t r = 0; r < 4; ++r ) for ( size_t c = 0; c < 4; ++c ) EXPECT_EQ( t(c, r), m(r, c) );
	pod::Matrix4f near = m; near[5] += 1.0e-4f;
	EXPECT_TRUE( limen::matrix::equals( m, near, 1.0e-3f ) ); EXPECT_FALSE( limen::matrix::equals( m, near, 1.0e-5f ) );
})

// a unit quaternion turns a vector as its matrix does, and a zeroed one (a component nobody set) leaves it as it is
TEST(Math_AQuaternionRotatesAsItsMatrixAndAZeroedOneLeavesAVector, {
	const pod::Vector3f v{ 1.5f, -2.0f, 0.25f };
	const auto q = limen::quaternion::axisAngle( limen::vector::normalize( pod::Vector3f{ 0.3f, 1.0f, -0.5f } ), 0.9f );
	const pod::Vector3f byQuaternion = limen::quaternion::rotate( q, v ), byMatrix = limen::matrix::multiply( limen::quaternion::matrix( q ), v, 0.0f );
	EXPECT_NEAR( byQuaternion.x, byMatrix.x, 1.0e-4f ); EXPECT_NEAR( byQuaternion.y, byMatrix.y, 1.0e-4f ); EXPECT_NEAR( byQuaternion.z, byMatrix.z, 1.0e-4f );
	const pod::Vector3f byZero = limen::quaternion::rotate( pod::Quaternion<>{ 0, 0, 0, 0 }, v );
	EXPECT_EQ( byZero.x, v.x ); EXPECT_EQ( byZero.y, v.y ); EXPECT_EQ( byZero.z, v.z );
})

// a turn that looks along a way: its forward (+z) goes that way and its up as near the up given as it can be, whichever way it looks (it built the
// turn back, and a pedestal's gun fired along the x axis backwards)
TEST(Quaternion_LookAtTurnsForwardToTheWayAndUpToTheUp, {
	for ( const auto& way : { pod::Vector3f{ 1, 0, 0 }, pod::Vector3f{ -1, 0, 0 }, pod::Vector3f{ 0, 0, 1 }, pod::Vector3f{ 0, 0, -1 }, limen::vector::normalize( pod::Vector3f{ 1, 0.5f, -2 } ) } ) {
		const auto q = limen::quaternion::lookAt( way, pod::Vector3f{ 0, 1, 0 } );
		const auto forward = limen::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } ), up = limen::quaternion::rotate( q, pod::Vector3f{ 0, 1, 0 } );
		EXPECT_NEAR( forward.x, way.x, 1.0e-4f ); EXPECT_NEAR( forward.y, way.y, 1.0e-4f ); EXPECT_NEAR( forward.z, way.z, 1.0e-4f );
		EXPECT_GT( up.y, 0.5f );
	}
})

// a seed sets what the game's random streams draw, the same each time it is set; what is heard draws from its own stream, so the world's draws are
// the same whatever sounds played between them; a count's draw is under it, a range's inside it
TEST(Random_ASeedDrawsTheSameAndSoundsDrawOnTheirOwn, {
	limen::random::seed( 1234 );
	uint32_t first[8]; for ( auto& v : first ) v = limen::random::next();
	limen::random::seed( 1234 );
	for ( size_t i = 0; i < 8; ++i ) {
		if ( i == 3 ) for ( int k = 0; k < 5; ++k ) limen::random::sound.next();
		EXPECT_EQ( limen::random::next(), first[i] );
	}
	limen::random::seed( 1235 );
	EXPECT_TRUE( limen::random::next() != first[0] );
	bool under = true, inside = true;
	for ( int i = 0; i < 1000; ++i ) {
		under = under && limen::random::below( 7 ) < 7;
		const float f = limen::random::between( -2.0f, 3.0f ); inside = inside && f >= -2.0f && f < 3.0f;
	}
	EXPECT_TRUE( under ); EXPECT_TRUE( inside );
	EXPECT_EQ( limen::random::below( 0 ), (size_t) 0 ); EXPECT_EQ( limen::random::between( 4.0f, 4.0f ), 4.0f );
})
