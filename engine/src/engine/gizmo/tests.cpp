#include <limen/engine/gizmo/gizmo.h>
#include <limen/engine/editor/editor.h>
#include <limen/utils/tests/tests.h>

namespace {
	// looking at the origin from `eye`
	limen::gizmo::View viewFrom( const pod::Vector3f& eye ) {
		limen::gizmo::View view;
		view.eye = limen::editor::transformOf( limen::editor::orbitOf( eye, pod::Vector3f{ 0, 0, 0 } - eye, limen::vector::norm( eye ) ) );
		view.fov = 1.2f;
		view.aspect = 16.0f / 9.0f;
		view.size = { 1280, 720 };
		return view;
	}
	pod::Vector2f pixelOf( const limen::gizmo::View& view, const pod::Vector3f& point ) { const auto p = view.project( point ); return { p.x, p.y }; }
	float rotationNear( const pod::Quaternion<>& a, const pod::Quaternion<>& b ) { return std::fabs( a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w ); }
}

// a point's pixel and the ray through that pixel agree (`test Gizmo`)
TEST(Gizmo_APointsPixelsRayGoesThroughIt, {
	const auto view = viewFrom( { 3, 2, -6 } );
	const pod::Vector3f points[] = { { 0, 0, 0 }, { 1, 0.5f, 2 }, { -2, 1, 1 } };
	for ( const auto& point : points ) {
		const auto ray = view.ray( pixelOf( view, point ) );
		const auto to = point - ray.origin;
		const auto off = to - ray.direction * limen::vector::dot( to, ray.direction );
		EXPECT_LT( limen::vector::norm( off ), 1.0e-3f );
	}
})

// an arm moves the transform along its axis as far as the mouse went along it
TEST(Gizmo_AnArmMovesAlongItsAxis, {
	const auto view = viewFrom( { 3, 2, -6 } );
	pod::Transform<> world;
	limen::gizmo::Gizmo gizmo;
	const float arm = gizmo.length * view.pixel( world.position );
	EXPECT_TRUE( limen::gizmo::begin( gizmo, view, world, pixelOf( view, { arm * 0.6f, 0, 0 } ) ) );
	EXPECT_EQ( gizmo.active, (int) limen::gizmo::X );
	const auto moved = limen::gizmo::drag( gizmo, view, pixelOf( view, { arm * 0.6f + 1.0f, 0, 0 } ), false );
	EXPECT_NEAR( moved.position.x, 1.0f, 1.0e-2f ); EXPECT_NEAR( moved.position.y, 0.0f, 1.0e-3f ); EXPECT_NEAR( moved.position.z, 0.0f, 1.0e-3f );
	const auto snapped = limen::gizmo::drag( gizmo, view, pixelOf( view, { arm * 0.6f + 1.1f, 0, 0 } ), true );
	EXPECT_NEAR( snapped.position.x, 1.0f, 1.0e-4f ); // to a quarter
	limen::gizmo::end( gizmo );
	EXPECT_EQ( gizmo.active, (int) limen::gizmo::NONE );
	EXPECT_FALSE( limen::gizmo::begin( gizmo, view, world, { 5, 5 } ) ); // nothing there
})

// a ring turns the transform so the point of it that was taken follows the mouse, whichever way the axis faces
TEST(Gizmo_ARingsPointFollowsTheMouse, {
	for ( float side : { -1.0f, 1.0f } ) {
		const auto view = viewFrom( { 0.2f, 0.3f, 6.0f * side } );
		pod::Transform<> world;
		limen::gizmo::Gizmo gizmo;
		gizmo.mode = limen::gizmo::Mode::TURN;
		const float radius = gizmo.length * view.pixel( world.position );
		const pod::Vector3f taken = limen::quaternion::rotate( limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 0.785f ), pod::Vector3f{ radius, 0, 0 } ); // on the Z ring and no other (at no angle the Y ring goes through it too)
		EXPECT_TRUE( limen::gizmo::begin( gizmo, view, world, pixelOf( view, taken ) ) );
		EXPECT_EQ( gizmo.active, (int) limen::gizmo::Z );
		const auto turn = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 0.5f );
		limen::gizmo::drag( gizmo, view, pixelOf( view, limen::quaternion::rotate( limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 0.25f ), taken ) ), false ); // (on the way)
		const auto turned = limen::gizmo::drag( gizmo, view, pixelOf( view, limen::quaternion::rotate( turn, taken ) ), false );
		EXPECT_NEAR( rotationNear( turned.orientation, turn ), 1.0f, 2.0e-3f );
	}
})

// an arm of the sizes scales by how much further out along it the mouse is than where it took it: twice as far, twice the size
TEST(Gizmo_ASizeArmScalesAlongIt, {
	const auto view = viewFrom( { 3, 2, -6 } );
	pod::Transform<> world;
	limen::gizmo::Gizmo gizmo;
	gizmo.mode = limen::gizmo::Mode::SIZE;
	const float arm = gizmo.length * view.pixel( world.position );
	EXPECT_TRUE( limen::gizmo::begin( gizmo, view, world, pixelOf( view, { 0, arm * 0.7f, 0 } ) ) );
	EXPECT_EQ( gizmo.active, (int) limen::gizmo::Y );
	const auto sized = limen::gizmo::drag( gizmo, view, pixelOf( view, { 0, arm * 1.4f, 0 } ), false );
	EXPECT_NEAR( sized.scale.y, 2.0f, 2.0e-2f ); EXPECT_NEAR( sized.scale.x, 1.0f, 1.0e-6f );
})

// an orthographic view: its rays all one way, a point's pixel's through it (one behind the eye too, as far as it sees), a pixel as long anywhere; an arm drags
// along its axis as far as the mouse went along it, as in a perspective one
TEST(Gizmo_AnOrthographicViewsRaysAreParallel, {
	auto view = viewFrom( { 0, 0, -6 } );
	view.height = 4.0f;
	view.behind = 100.0f;
	const pod::Vector3f points[] = { { 0, 0, 0 }, { 1, 0.5f, 2 }, { -2, 1, -10 } }; // (the last behind the eye)
	const auto forward = view.ray( { 640, 360 } ).direction;
	for ( const auto& point : points ) {
		const auto at = view.project( point );
		EXPECT_GT( at.z, 0.0f );
		const auto ray = view.ray( { at.x, at.y } );
		EXPECT_LT( limen::vector::norm( ray.direction - forward ), 1.0e-5f );
		const auto to = point - ray.origin;
		EXPECT_LT( limen::vector::norm( to - ray.direction * limen::vector::dot( to, ray.direction ) ), 1.0e-3f );
	}
	EXPECT_NEAR( view.pixel( { 0, 0, 0 } ), view.pixel( { 0, 0, 50 } ), 1.0e-6f );
	EXPECT_NEAR( view.pixel( { 0, 0, 0 } ), 4.0f / 720.0f, 1.0e-6f );
	pod::Transform<> world;
	limen::gizmo::Gizmo gizmo;
	const float arm = gizmo.length * view.pixel( world.position );
	EXPECT_TRUE( limen::gizmo::begin( gizmo, view, world, pixelOf( view, { arm * 0.6f, 0, 0 } ) ) );
	EXPECT_EQ( gizmo.active, (int) limen::gizmo::X );
	const auto moved = limen::gizmo::drag( gizmo, view, pixelOf( view, { arm * 0.6f + 1.0f, 0, 0 } ), false );
	EXPECT_NEAR( moved.position.x, 1.0f, 1.0e-2f );
	limen::gizmo::end( gizmo );
})
