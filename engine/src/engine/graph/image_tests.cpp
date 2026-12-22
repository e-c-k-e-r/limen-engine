#include <limen/engine/graph/graph.h>
#include <limen/utils/tests/tests.h>

TEST(Image_HalvingAnImageTakesTheMeanOfEachTwoByTwo, {
	pod::Image image;
	image.size = { 4, 2 }; image.channels = 1; image.bpp = 8;
	image.pixels = { 0, 4, 100, 100,  8, 12, 100, 104 };
	const auto half = limen::image::halve( image );
	EXPECT_EQ( half.size.x, 2u ); EXPECT_EQ( half.size.y, 1u );
	EXPECT_EQ( (int) half.pixels[0], 6 ); // 0 4 8 12
	EXPECT_EQ( (int) half.pixels[1], 101 ); // 100 100 100 104: 101
	image.size = { 3, 3 }; image.pixels = { 0, 0, 90, 0, 0, 90, 30, 30, 90 };
	const auto odd = limen::image::halve( image );
	EXPECT_EQ( odd.size.x, 1u ); EXPECT_EQ( odd.size.y, 1u );
	image.size = { 1, 4 };
	EXPECT_EQ( limen::image::halve( image ).size.x, 1u );
})

TEST(Image_AnImageThatOneOfTheSameNameReplacesIsFreed, {
	if ( !limen::renderer::backend ) return; // no renderer to make a texture with

	limen::graph::Resources target, incoming;
	pod::Image image;
	limen::image::load( image, pod::Image::container_t( 4 * 4 * 4, 0 ), { 4, 4 }, 8, 4 );
	for ( const char* name : { "replaced", "shared", "alone" } ) {
		target.images[name].texture = limen::renderer::createTexture( image, limen::renderer::TextureDesc{} );
		EXPECT_TRUE( target.images[name].texture != 0 );
	}
	incoming.images["replaced"];
	incoming.images["shared"].texture = target.images["shared"].texture; // the very same texture: nothing is replaced
	incoming.images["new"]; // not in the target

	EXPECT_EQ( limen::graph::releaseReplacedImages( target, incoming ), (size_t) 1 );
	EXPECT_TRUE( target.images["replaced"].texture == 0 );
	EXPECT_TRUE( target.images["shared"].texture != 0 );
	EXPECT_TRUE( target.images["alone"].texture != 0 );
	EXPECT_EQ( limen::graph::releaseReplacedImages( target, incoming ), (size_t) 0 ); // once

	limen::renderer::destroyTexture( target.images["shared"].texture ); // the incoming one is the same
	limen::renderer::destroyTexture( target.images["alone"].texture );
})

TEST(Image_AnImageOfTheSamePixelsIsTheOneThatIsThereForBoth, {
	if ( !limen::renderer::backend ) return;

	limen::graph::Resources target, incoming;
	limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, 7 ), other( 4 * 4 * 4, 9 );
	for ( const char* name : { "same", "different" } ) {
		limen::image::load( target.images[name].data, pixels, { 4, 4 }, 8, 4 );
		target.images[name].desc.srgb = true;
		target.images[name].texture = limen::renderer::createTexture( target.images[name].data, target.images[name].desc );
	}
	limen::image::load( incoming.images["same"].data, pixels, { 4, 4 }, 8, 4 ); // a model that is in the scene twice
	limen::image::load( incoming.images["different"].data, other, { 4, 4 }, 8, 4 ); // another picture of that name

	size_t shared = 0;
	EXPECT_EQ( limen::graph::releaseReplacedImages( target, incoming, &shared ), (size_t) 1 ); // the different one is freed...
	EXPECT_EQ( shared, (size_t) 1 ); // ...and the same one is not uploaded again
	EXPECT_TRUE( incoming.images["same"].texture != 0 );
	EXPECT_TRUE( incoming.images["same"].texture == target.images["same"].texture );
	EXPECT_TRUE( incoming.images["same"].desc.srgb ); // its upload settings go with it: the merge replaces the old one with the incoming
	EXPECT_TRUE( incoming.images["different"].texture == 0 );
	EXPECT_TRUE( target.images["different"].texture == 0 );

	limen::renderer::destroyTexture( target.images["same"].texture ); // the incoming one is the same
})

TEST(Image_TheRegistrysImagesAreUploadedAgainAsTheyWereDescribed, {
	if ( !limen::renderer::backend ) return;

	limen::graph::Resources resources;
	limen::image::load( resources.images["flat"].data, pod::Image::container_t( 4 * 4 * 4, 3 ), { 4, 4 }, 8, 4 );
	resources.images["flat"].desc.srgb = true;
	resources.images["flat"].desc.filter = limen::renderer::TextureFilter::NEAREST;
	resources.images["cube"].kind = limen::renderer::TextureKind::CUBE; // six faces stacked down the image
	resources.images["cube"].desc.layers = 6;
	limen::image::load( resources.images["cube"].data, pod::Image::container_t( 4 * 24 * 4, 5 ), { 4, 24 }, 8, 4 );
	resources.images["streamed"].texture = 77; // pixels not loaded yet; its texture was lost with the renderer
	resources.images["streamed"].detail = 2;

	EXPECT_EQ( limen::graph::reupload( resources ), (size_t) 2 );
	EXPECT_TRUE( resources.images["flat"].texture != 0 );
	EXPECT_TRUE( resources.images["cube"].texture != 0 );
	EXPECT_TRUE( resources.images["cube"].desc.kind == limen::renderer::TextureKind::CUBE ); // drawn as its kind
	EXPECT_TRUE( resources.images["flat"].desc.srgb && resources.images["flat"].desc.filter == limen::renderer::TextureFilter::NEAREST ); // as it was
	EXPECT_TRUE( resources.images["streamed"].texture == 0 );
	EXPECT_EQ( (int) resources.images["streamed"].detail, 0 );

	limen::renderer::destroyTexture( resources.images["flat"].texture );
	limen::renderer::destroyTexture( resources.images["cube"].texture );
})

TEST(Image_ALightmapsRGBEIsShownToneMappedAndGammaCorrected, {
	pod::Image image;
	image.size = { 3, 1 }; image.channels = 4; image.bpp = 8;
	image.pixels = { 255, 0, 0, 128,  10, 20, 30, 0,  128, 128, 128, 129 };
	limen::image::decodeRGBE( image );
	// 1.0 -> 1 / ( 1 + 1 ) = 0.5 -> 0.5 ^ ( 1 / 2.2 ) = 0.730 -> 186
	EXPECT_EQ( (int) image.pixels[0], 186 ); EXPECT_EQ( (int) image.pixels[1], 0 ); EXPECT_EQ( (int) image.pixels[3], 255 );
	// no exponent: nothing, opaque
	EXPECT_EQ( (int) image.pixels[4], 0 ); EXPECT_EQ( (int) image.pixels[6], 0 ); EXPECT_EQ( (int) image.pixels[7], 255 );
	// 128 * 2 / 255 = 1.004 -> 186 again
	EXPECT_EQ( (int) image.pixels[8], 186 );
	// an atlas's: its bpp is a pixel's bits
	pod::Image atlas; atlas.size = { 1, 1 }; atlas.channels = 4; atlas.bpp = 32; atlas.pixels = { 255, 255, 255, 128 };
	limen::image::decodeRGBE( atlas );
	EXPECT_EQ( (int) atlas.pixels[0], 186 );
	// not a byte a channel of four: left as it is
	pod::Image grey; grey.size = { 1, 1 }; grey.channels = 1; grey.bpp = 8; grey.pixels = { 77 };
	limen::image::decodeRGBE( grey );
	EXPECT_EQ( (int) grey.pixels[0], 77 );
})
