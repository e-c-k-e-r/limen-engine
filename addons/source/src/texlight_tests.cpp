// VRAD's texture lights as the radiance of their faces (`test TexLight`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/texlight.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	ext::valve::EmittingFace square( float x, float size, int32_t key ) {
		ext::valve::EmittingFace face;
		face.points = { { x, 0, 0 }, { x + size, 0, 0 }, { x + size, size, 0 }, { x, size, 0 } };
		face.normal = { 0, 0, 1 };
		face.area = size * size;
		face.key = key;
		return face;
	}
}

TEST(TexLight_AFacesRadianceIsPiTimesWhatItsPatchesSendOverItsArea, {
	const limen::stl::vector<ext::valve::EmittingFace> faces = { ::square( 0, 64, 7 ) };
	const limen::stl::vector<ext::valve::SurfaceEmitter> emitters = { { { 16, 32, 0 }, { 0, 0, 1 }, { 100, 200, 300 } }, { { 48, 32, 0 }, { 0, 0, 1 }, { 100, 200, 300 } } };
	size_t unplaced = 99;
	const auto lights = ext::valve::textureLights( faces, emitters, &unplaced );
	EXPECT_EQ( unplaced, (size_t) 0 );
	EXPECT_TRUE( lights.count( 7 ) == 1 );
	if ( lights.count( 7 ) ) {
		const auto& light = lights.at( 7 );
		EXPECT_NEAR( light.x, 3.14159265f * 200.0f / 4096.0f, 1.0e-5f );
		EXPECT_NEAR( light.z, 3.14159265f * 600.0f / 4096.0f, 1.0e-5f );
	}
})

TEST(TexLight_AnEmitterOffItsFaceOrFacingAwayIsOnNone, {
	const limen::stl::vector<ext::valve::EmittingFace> faces = { ::square( 0, 64, 1 ) };
	// beyond the outline, above the plane, facing the other way
	const limen::stl::vector<ext::valve::SurfaceEmitter> emitters = { { { 100, 32, 0 }, { 0, 0, 1 }, { 1, 1, 1 } }, { { 32, 32, 8 }, { 0, 0, 1 }, { 1, 1, 1 } }, { { 32, 32, 0 }, { 0, 0, -1 }, { 1, 1, 1 } } };
	size_t unplaced = 0;
	const auto lights = ext::valve::textureLights( faces, emitters, &unplaced );
	EXPECT_EQ( unplaced, (size_t) 3 );
	EXPECT_TRUE( lights.empty() );
})

TEST(TexLight_AKeysFacesShareOneRadianceOverTheirLitArea, {
	// two faces of one material, one lit twice as much per area; an unlit face of it takes no part (VRAD lit every face of it, one it has none on is not one)
	const limen::stl::vector<ext::valve::EmittingFace> faces = { ::square( 0, 32, 3 ), ::square( 100, 32, 3 ), ::square( 200, 32, 3 ) };
	const limen::stl::vector<ext::valve::SurfaceEmitter> emitters = { { { 16, 16, 0 }, { 0, 0, 1 }, { 10, 10, 10 } }, { { 116, 16, 0 }, { 0, 0, 1 }, { 20, 20, 20 } } };
	const auto lights = ext::valve::textureLights( faces, emitters );
	EXPECT_TRUE( lights.size() == 1 && lights.count( 3 ) == 1 );
	if ( lights.count( 3 ) ) EXPECT_NEAR( lights.at( 3 ).y, 3.14159265f * 30.0f / 2048.0f, 1.0e-5f );
})

TEST(TexLight_AStripsFacesInOnePlaneAreOneRectangle, {
	// a strip 4 wide cut into faces 64 and 32 long (Portal's recessed lights, cut where the ceiling's brushes are), and one the other way on
	auto strip = []( float x0, float x1, int32_t key ) {
		ext::valve::EmittingFace face;
		face.points = { { x0, 0, 0 }, { x1, 0, 0 }, { x1, 4, 0 }, { x0, 4, 0 } };
		face.normal = { 0, 0, -1 };
		face.area = ( x1 - x0 ) * 4.0f;
		face.key = key;
		return face;
	};
	const limen::stl::vector<ext::valve::EmittingFace> faces = { strip( 0, 64, 1 ), strip( 64, 96, 2 ), strip( 200, 264, 1 ) };
	const limen::stl::unordered_map<int32_t, pod::Vector3f> radiance = { { 1, { 1, 2, 3 } }, { 2, { 1, 2, 3 } } };
	const auto rectangles = ext::valve::lightRectangles( faces, radiance );
	EXPECT_EQ( rectangles.size(), (size_t) 2 );
	bool joined = false;
	for ( const auto& r : rectangles ) {
		if ( std::abs( std::sqrt( r.across.x * r.across.x + r.across.y * r.across.y + r.across.z * r.across.z ) - 48.0f ) > 1.0e-3f ) continue;
		joined = true;
		EXPECT_NEAR( r.centre.x, 48.0f, 1.0e-3f ); EXPECT_NEAR( r.centre.y, 2.0f, 1.0e-3f ); EXPECT_NEAR( r.centre.z, 0.0f, 1.0e-3f );
		EXPECT_NEAR( std::sqrt( r.along.x * r.along.x + r.along.y * r.along.y + r.along.z * r.along.z ), 2.0f, 1.0e-3f );
		EXPECT_NEAR( r.normal.z, -1.0f, 1.0e-6f ); EXPECT_NEAR( r.radiance.z, 3.0f, 1.0e-6f );
	}
	EXPECT_TRUE( joined );
})

TEST(TexLight_AFaceThatIsNotARectangleSendsWhatItDidOverItsRectangle, {
	// a triangle, half of its rectangle: the rectangle sends half as much, the same in all
	ext::valve::EmittingFace face;
	face.points = { { 0, 0, 0 }, { 10, 0, 0 }, { 0, 10, 0 } };
	face.normal = { 0, 0, 1 };
	face.area = 50.0f;
	face.key = 4;
	const auto rectangles = ext::valve::lightRectangles( { face }, { { 4, { 2, 2, 2 } } } );
	EXPECT_EQ( rectangles.size(), (size_t) 1 );
	if ( rectangles.size() == 1 ) {
		const auto& r = rectangles[0];
		const float area = 4.0f * std::sqrt( r.across.x * r.across.x + r.across.y * r.across.y + r.across.z * r.across.z ) * std::sqrt( r.along.x * r.along.x + r.along.y * r.along.y + r.along.z * r.along.z );
		EXPECT_NEAR( r.radiance.x * area, 2.0f * 50.0f, 1.0e-2f );
	}
})
#endif
