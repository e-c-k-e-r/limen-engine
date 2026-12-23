// a model's CPU picture for the spawn menu's icons: framed, depth tested, clear round it, and a Source model drawn
#include <limen/engine/graph/icon.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/tests/tests.h>

namespace {
	using Triangle = limen::graph::pictures::Triangle;
	Triangle flat( float z, const pod::Vector4f& color, float size = 1.0f ) {
		Triangle t;
		t.position[0] = { -size, -size, z }; t.position[1] = { size, -size, z }; t.position[2] = { 0, size, z };
		for ( auto& n : t.normal ) n = { 0, 0, 1 };
		t.color = color;
		return t;
	}
	pod::Vector4f pixel( const pod::Image& image, uint32_t x, uint32_t y ) {
		const auto& p = image.pixels;
		const size_t at = ( (size_t) y * image.size.x + x ) * 4;
		return { p[at] / 255.0f, p[at + 1] / 255.0f, p[at + 2] / 255.0f, p[at + 3] / 255.0f };
	}
}

TEST(Icon_ATriangleFillsItsFrameAndTheRestIsClear, {
	const auto image = limen::graph::pictures::draw( { flat( 0, { 1, 0, 0, 1 } ) }, 32, { 0, 0, 1 } );
	EXPECT_TRUE( image.size.x == 32 && image.size.y == 32 && image.channels == 4 );
	const auto middle = pixel( image, 16, 18 );
	EXPECT_TRUE( middle.w > 0.99f && middle.x > 0.5f && middle.y < 0.01f && middle.z < 0.01f );
	EXPECT_TRUE( pixel( image, 0, 0 ).w < 0.01f ); // a corner beside its tip
	// framed: its base spans the picture, within the margin
	EXPECT_TRUE( pixel( image, 2, 29 ).w > 0.5f && pixel( image, 29, 29 ).w > 0.5f );
})

TEST(Icon_ANearerTriangleHidesAFartherOne, {
	// the green is nearer the eye, +z toward it, whether drawn first or last
	for ( bool greenFirst : { true, false } ) {
		limen::stl::vector<Triangle> triangles = { flat( -0.5f, { 1, 0, 0, 1 } ), flat( 0.5f, { 0, 1, 0, 1 } ) };
		if ( greenFirst ) std::swap( triangles[0], triangles[1] );
		const auto middle = pixel( limen::graph::pictures::draw( triangles, 32, { 0, 0, 1 } ), 16, 18 );
		EXPECT_TRUE( middle.y > 0.5f && middle.x < 0.01f );
	}
})

TEST_WHEN(Icon_ASourceModelIsDrawn, limen::vfs::exists( "valve://models/props_c17/oildrum001.mdl" ), {
	const limen::stl::string drum = "valve://models/props_c17/oildrum001.mdl";
	pod::Image image;
	EXPECT_TRUE( limen::graph::picture( drum, image, 64 ) );
	size_t opaque = 0, clear = 0;
	for ( uint32_t y = 0; y < 64; ++y ) for ( uint32_t x = 0; x < 64; ++x ) { const float a = pixel( image, x, y ).w; opaque += a > 0.99f; clear += a < 0.01f; }
	EXPECT_TRUE( opaque > 64 * 64 / 5 && clear > 64 * 4 ); // a drum fills much of it, clear round it
})
