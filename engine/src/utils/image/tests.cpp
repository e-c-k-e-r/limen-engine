#include <limen/utils/image/image.h>
#include <limen/utils/renderer/enums.h>
#include <limen/utils/tests/tests.h>

// a PNG of layers (a bitmap animation's frames, one after another in its rows) says how many: read, it is them again
TEST(Image_APngOfLayersReadsBackAsThem, {
	pod::Image::container_t pixels( 2 * 6 * 4 );
	for ( size_t i = 0; i < pixels.size(); ++i ) pixels[i] = (uint8_t) ( i * 7 );
	pod::Image layered; limen::image::load( layered, pixels, { 2, 6 }, 8, 4 );
	limen::image::layers( layered, 3 );
	EXPECT_EQ( (int) layered.size.y, 2 );
	for ( const bool flip : { false, true } ) {
		limen::stl::vector<uint8_t> png;
		limen::image::save( layered, png, flip, "png" );
		pod::Image read;
		EXPECT_TRUE( limen::image::open( read, png, "png", flip ) );
		EXPECT_EQ( (int) read.layers, 3 );
		EXPECT_EQ( (int) read.size.y, 2 );
		EXPECT_TRUE( read.pixels == layered.pixels );
	}
	// one layer says nothing
	pod::Image single; limen::image::load( single, pixels, { 2, 6 }, 8, 4 );
	limen::stl::vector<uint8_t> png;
	limen::image::save( single, png, false, "png" );
	pod::Image read;
	EXPECT_TRUE( limen::image::open( read, png, "png", false ) );
	EXPECT_EQ( (int) read.layers, 1 );
	EXPECT_EQ( (int) read.size.y, 6 );
})

#if LIMEN_USE_DC_TEXCONV
#include <limen/ext/texconv/texconv.h>

// a .dtex reads on any platform: its pixels as they are, in its PVR layout's engine format
TEST(Image_ADtexIsReadAsItsPVRLayout, {
	pod::Image::container_t opaque( 16 * 16 * 4, 255 );
	pod::Image source; limen::image::load( source, opaque, { 16, 16 }, 8, 4 );
	limen::stl::vector<uint8_t> bytes;
	ext::texconv::save( ext::texconv::convert( source, "RGB565" ), bytes );
	pod::Image image;
	EXPECT_TRUE( limen::image::open( image, bytes, "dtex", false ) );
	EXPECT_EQ( (int) image.format, (int) limen::renderer::enums::Format::PVR_RGB565_TWID );
	EXPECT_EQ( (int) image.size.x, 16 ); EXPECT_EQ( (int) image.channels, 3 );
	EXPECT_EQ( (int) image.pixels.size(), 16 * 16 * 2 );

	// see-through: ARGB4444, VQ compressed
	source.pixels[3] = 128;
	bytes.clear();
	ext::texconv::save( ext::texconv::convert( source, "auto" ), bytes );
	EXPECT_TRUE( limen::image::open( image, bytes, "dtex", false ) );
	EXPECT_EQ( (int) image.format, (int) limen::renderer::enums::Format::PVR_ARGB4444_VQ_TWID );
	EXPECT_EQ( (int) image.channels, 4 );
})
#endif
