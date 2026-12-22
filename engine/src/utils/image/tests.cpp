#include <limen/utils/image/image.h>
#include <limen/utils/renderer/enums.h>
#include <limen/utils/tests/tests.h>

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
