#include <limen/utils/mesh/lighting.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/tests/tests.h>

namespace {
	pod::Light pointLight( const pod::Vector3f& at, float power, int type = 1 ) { pod::Light l; l.position = at; l.color = { 1, 1, 1 }; l.intensity = power; l.type = type; return l; }
}

// a vertex's light is the engine's Lambert: 1 / (1 + d^2) by the cosine, in the world's lengths whatever its object's scale; a sun along its direction; none facing away
TEST(Lighting_AVertexIsLitAsTheLambertPath, {
	const pod::Light lights[2] = { pointLight( { 0, 2, 0 }, 1.0f ), pod::Light{} };
	limen::mesh::Lighting lighting;
	lighting.choose( lights, 2, limen::matrix::identity(), { 0, 0, 0 }, 1.0f, false, 4 );
	EXPECT_EQ( lighting.lights.size(), (size_t) 1 ); // (the empty entry at the end is not a light)
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 3, 0 } ).x, 1.0f / 5.0f, 1.0e-4f );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 1, 1, 0 } ).y, 0.70710678f / 5.0f, 1.0e-4f );
	EXPECT_EQ( lighting.at( { 0, 0, 0 }, { 0, -1, 0 } ).z, 0.0f );
	// an object twice the world's size: the light 4 m off in the world is 2 of its own lengths off
	const pod::Light far[1] = { pointLight( { 0, 4, 0 }, 1.0f ) };
	lighting.choose( far, 1, limen::matrix::scale( limen::matrix::identity(), pod::Vector3f{ 2, 2, 2 } ), { 0, 0, 0 }, 1.0f, false, 4 );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 1, 0 } ).x, 1.0f / 17.0f, 1.0e-4f );
	// a sun that shines down, through a turned object
	pod::Light sun = pointLight( {}, 0.5f, 4 ); sun.direction = { 0, -1, 0 };
	const pod::Matrix4f turned = limen::quaternion::matrix( limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 1.5707963f ) );
	lighting.choose( &sun, 1, turned, { 0, 0, 0 }, 1.0f, false, 4 );
	const pod::Vector3f up = limen::matrix::multiply( limen::matrix::inverse( turned ), pod::Vector3f{ 0, 1, 0 }, 0.0f ); // (the world's up, in the object's space)
	EXPECT_NEAR( lighting.at( { 5, 5, 5 }, up ).x, 0.5f, 1.0e-4f );
})

// a radius ends a light smoothly, a spot lights its cone, and only so many lights are chosen: the strongest at the draw, the moving ones alone when asked
TEST(Lighting_ChoosesTheStrongestThatReach, {
	pod::Light near = pointLight( { 0, 1, 0 }, 1.0f ), strong = pointLight( { 0, 3, 0 }, 100.0f ), moving = pointLight( { 0, 2, 0 }, 1.0f, -1 ), outside = pointLight( { 0, 50, 0 }, 1000.0f );
	outside.range = 10.0f;
	pod::Light cascade = pointLight( {}, 1.0f, 4 ); cascade.cascadeNear = 8.0f; // (a sun's second cascade: the same light again)
	const pod::Light lights[5] = { near, strong, moving, outside, cascade };
	limen::mesh::Lighting lighting;
	lighting.choose( lights, 5, limen::matrix::identity(), { 0, 0, 0 }, 0.5f, false, 2 );
	EXPECT_EQ( lighting.lights.size(), (size_t) 2 );
	EXPECT_NEAR( lighting.lights[0].color.x, 100.0f, 1.0e-4f ); // (100 / (1 + 2.5^2) before 1 / (1 + 0.5^2))
	EXPECT_NEAR( lighting.lights[1].position.y, 1.0f, 1.0e-4f );
	lighting.choose( lights, 5, limen::matrix::identity(), { 0, 0, 0 }, 0.5f, true, 4 );
	EXPECT_EQ( lighting.lights.size(), (size_t) 1 );
	EXPECT_NEAR( lighting.lights[0].position.y, 2.0f, 1.0e-4f );
	// the window: (1 - (d^2 / r^2)^2)^2
	pod::Light windowed = pointLight( { 0, 1, 0 }, 1.0f ); windowed.range = 2.0f;
	lighting.choose( &windowed, 1, limen::matrix::identity(), { 0, 0, 0 }, 0.0f, false, 4 );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 1, 0 } ).x, 0.5f * ( 1.0f - 0.0625f ) * ( 1.0f - 0.0625f ), 1.0e-4f );
	// a spot shining down, its cone 30 degrees: lit under it, not beside it
	pod::Light spot = pointLight( { 0, 1, 0 }, 1.0f, 2 ); spot.direction = { 0, -1, 0 }; spot.cosOuter = 0.8660254f; spot.cosInner = 0.9659258f;
	lighting.choose( &spot, 1, limen::matrix::identity(), { 0, 0, 0 }, 2.0f, false, 4 );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 1, 0 } ).x, 0.5f, 1.0e-4f );
	EXPECT_EQ( lighting.at( { 1, 0, 0 }, { 0, 1, 0 } ).x, 0.0f );
})

// a Source spot's light goes as the cosine of the angle from its axis as well (pod::Light::lobe, VRAD's dot2): half at 60 degrees inside its cone
TEST(Lighting_ASourceSpotsLightGoesAsTheCosineFromItsAxis, {
	pod::Light spot = pointLight( { 0, 1, 0 }, 1.0f, 2 ); spot.direction = { 0, -1, 0 }; spot.cosOuter = -0.5f; spot.cosInner = 0.0f; // (inner cone 90 degrees)
	limen::mesh::Lighting lighting;
	const pod::Vector3f at = { 1.7320508f, 0, 0 }, toward = { -0.8660254f, 0.5f, 0 }; // (60 degrees off its axis, facing it)
	lighting.choose( &spot, 1, limen::matrix::identity(), at, 0.0f, false, 4 );
	const float plain = lighting.at( at, toward ).x;
	spot.lobe = 1.0f;
	lighting.choose( &spot, 1, limen::matrix::identity(), at, 0.0f, false, 4 );
	EXPECT_NEAR( lighting.at( at, toward ).x, plain * 0.5f, 1.0e-4f );
	EXPECT_TRUE( plain > 0.0f );
})

// what a display shows of a light is the lightmaps' own: x / (1 + x), then gamma 1 / 2.2
TEST(Lighting_ALightIsDisplayedAsLightmapsAre, {
	EXPECT_EQ( limen::mesh::displayed( 0.0f ), 0 );
	EXPECT_EQ( limen::mesh::displayed( 1.0f ), (uint8_t) ( std::pow( 0.5f, 1.0f / 2.2f ) * 255.0f + 0.5f ) );
	EXPECT_EQ( limen::mesh::displayed( 1.0e9f ), 255 );
	EXPECT_EQ( limen::mesh::displayed( pod::Vector3f{ 0, 1.0e9f, 1.0e9f }, 0x80FF8000u ), 0x80008000u ); // (each channel times its own, the alpha kept)
})

// the light all around: a normal along a face reads it, one between faces reads them weighed by its components squared, one colour reads the same every
// way, and a turned object reads the world's cube along its own axes
TEST(Lighting_AnAmbientCubeIsReadByTheNormal, {
	auto same = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return std::fabs( a.x - b.x ) < 1.0e-4f && std::fabs( a.y - b.y ) < 1.0e-4f && std::fabs( a.z - b.z ) < 1.0e-4f; };
	const pod::Vector3f world[6] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 0 }, { 0, 1, 1 }, { 1, 0, 1 } };
	limen::mesh::Lighting lighting;
	lighting.choose( NULL, 0, limen::matrix::identity(), { 0, 0, 0 }, 1.0f, false, 4 );
	lighting.ambient( world, limen::matrix::identity() );
	EXPECT_TRUE( same( lighting.at( { 0, 0, 0 }, { 2, 0, 0 } ), world[0] ) );
	EXPECT_TRUE( same( lighting.at( { 0, 0, 0 }, { 0, -1, 0 } ), world[3] ) );
	EXPECT_TRUE( same( lighting.at( { 0, 0, 0 }, { 1, 0, 1 } ), ( world[0] + world[4] ) * 0.5f ) );
	const pod::Matrix4f turned = limen::quaternion::matrix( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.5707963f ) );
	lighting.choose( NULL, 0, turned, { 0, 0, 0 }, 1.0f, false, 4 );
	lighting.ambient( world, turned );
	const pod::Vector3f along = { turned[0], turned[1], turned[2] }; // (its +x in the world)
	int axis = 0;
	for ( int a = 1; a < 3; ++a ) if ( std::fabs( ( &along.x )[a] ) > std::fabs( ( &along.x )[axis] ) ) axis = a;
	EXPECT_TRUE( same( lighting.at( { 0, 0, 0 }, { 1, 0, 0 } ), world[axis * 2 + ( ( &along.x )[axis] < 0.0f ? 1 : 0 )] ) );
	limen::mesh::Lighting flat;
	flat.choose( NULL, 0, limen::matrix::identity(), { 0, 0, 0 }, 1.0f, false, 4 );
	flat.ambient( pod::Vector3f{ 0.25f, 0.25f, 0.28f } );
	EXPECT_TRUE( same( flat.at( { 0, 0, 0 }, { 0.3f, -0.5f, 0.8f } ), { 0.25f, 0.25f, 0.28f } ) );
})

// directional: a light far from the draw (twice its radius) reads as a direction with the light it gives the centre, a near one stays a point;
// ambient: all of them folded into the cube, read as their light along their direction
TEST(Lighting_FarLightsAreDirectionsAtTheCentre, {
	const pod::Light lights[2] = { pointLight( { 0, 10, 0 }, 1.0f ), pointLight( { 0, 1.5f, 0 }, 1.0f ) };
	limen::mesh::Lighting lighting;
	lighting.choose( lights, 2, limen::matrix::identity(), { 0, 0, 0 }, 1.0f, false, 4 );
	lighting.simplify( limen::mesh::Lighting::Mode::DIRECTIONAL );
	EXPECT_EQ( lighting.lights.size(), (size_t) 2 );
	for ( const auto& l : lighting.lights ) {
		if ( l.directional ) { EXPECT_NEAR( l.color.x, 1.0f / 101.0f, 1.0e-5f ); EXPECT_NEAR( l.direction.y, 1.0f, 1.0e-5f ); }
		else EXPECT_NEAR( l.position.y, 1.5f, 1.0e-5f );
	}
	const float nearby = ( 1.5f / std::sqrt( 2.5f ) ) / ( 1.0f + 2.5f ); // (the near one at (0.5, 0, 0), facing up)
	EXPECT_NEAR( lighting.at( { 0.5f, 0, 0 }, { 0, 1, 0 } ).x, 1.0f / 101.0f + nearby, 1.0e-4f );
	lighting.choose( lights, 2, limen::matrix::identity(), { 0, 0, 0 }, 1.0f, false, 4 );
	lighting.simplify( limen::mesh::Lighting::Mode::AMBIENT );
	EXPECT_TRUE( lighting.lights.empty() && lighting.cubed );
	EXPECT_NEAR( lighting.at( { 3, 0, 0 }, { 0, 1, 0 } ).x, 1.0f / 101.0f + 1.0f / 3.25f, 1.0e-4f );
	EXPECT_NEAR( lighting.at( { 3, 0, 0 }, { 0, -1, 0 } ).x, 0.0f, 1.0e-6f );
})

// a shadow map's light reaches a vertex as much as the map lets it, the other lights unshadowed; folded into the cube, none is shadowed
TEST(Lighting_AShadowMapTakesOnlyItsLightsShare, {
	pod::Light sun = pointLight( {}, 1.0f, 4 ); sun.direction = { 0, -1, 0 };
	const pod::Light lights[2] = { sun, pointLight( { 0, 2, 0 }, 1.0f ) };
	limen::mesh::Lighting lighting;
	lighting.choose( lights, 2, limen::matrix::identity(), { 0, 0, 0 }, 0.5f, false, 4 );
	lighting.shadow( 0 );
	EXPECT_TRUE( lighting.shadowed >= 0 && lighting.lights[lighting.shadowed].source == 0 );
	const float both = lighting.at( { 0, 0, 0 }, { 0, 1, 0 } ).x;
	EXPECT_NEAR( both, 1.0f + 0.2f, 1.0e-4f );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 1, 0 }, 0.0f ).x, 0.2f, 1.0e-4f );
	EXPECT_NEAR( lighting.at( { 0, 0, 0 }, { 0, 1, 0 }, 0.5f ).x, 0.5f + 0.2f, 1.0e-4f );
	lighting.shadow( 7 );
	EXPECT_EQ( lighting.shadowed, -1 );
	lighting.choose( lights, 2, limen::matrix::identity(), { 0, 0, 0 }, 0.5f, false, 4 );
	lighting.simplify( limen::mesh::Lighting::Mode::AMBIENT );
	lighting.shadow( 0 );
	EXPECT_EQ( lighting.shadowed, -1 );
})
