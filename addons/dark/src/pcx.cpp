#if LIMEN_USE_LGS
#include <limen/engine/asset/asset.h>
#include <limen/utils/init/init.h>
#include <limen/utils/image/image.h>
#include <limen/ext/lgs/common.h>
#include <limen/ext/lgs/pcx.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/file.h>

bool ext::lgs::loadPalette( const limen::stl::string& family, limen::stl::vector<uint8_t>& palette ) {
	if ( family.empty() ) return false;
	if ( !palette.empty() ) return true;

	limen::stl::vector<uint8_t> buffer;
	if ( limen::io::readAsBuffer(buffer, "FAM://" + family + "/full.pcx")) {
		if ( buffer.size() >= 769 && buffer[buffer.size() - 769] == 0x0C ) {
			palette.assign(buffer.end() - 768, buffer.end());
			return true;
		}
		buffer.clear();
	}

	if ( !limen::io::readAsBuffer(buffer, "FAM://" + family + "/full.gif") )
		return false;
	if ( buffer.size() < 13 || buffer[0] != 'G' || buffer[1] != 'I' || buffer[2] != 'F')
		return false;
	
	uint8_t packed = buffer[10];
	if ( !(packed & 0x80) ) return false;

	int gctSize = 2 << (packed & 0x07);
	int gctBytes = gctSize * 3;

	if ( buffer.size() < 13 + gctBytes) return false;

	palette.assign(buffer.begin() + 13, buffer.begin() + 13 + gctBytes);
	while ( palette.size() < 768 ) palette.emplace_back(0);
	return true;
}

bool ext::lgs::loadPcx( pod::Image& image, const limen::stl::vector<uint8_t>& buffer, const uint8_t* paletteData ) {
	if ( buffer.size() < 128 ) return false;
	if ( buffer[0] != 10 || buffer[2] != 1 ) return false;

	uint16_t xmin = buffer[4] | (buffer[5] << 8);
	uint16_t ymin = buffer[6] | (buffer[7] << 8);
	uint16_t xmax = buffer[8] | (buffer[9] << 8);
	uint16_t ymax = buffer[10] | (buffer[11] << 8);

	int width = xmax - xmin + 1;
	int height = ymax - ymin + 1;
	uint16_t bytesPerLine = buffer[66] | (buffer[67] << 8);

	limen::stl::vector<uint8_t> indices(bytesPerLine * height);
	size_t offset = 128;
	size_t dest = 0;

	while ( dest < indices.size() && offset < buffer.size() ) {
		uint8_t data = buffer[offset++];
		if ( (data & 0xC0) == 0xC0 ) {
			uint8_t runLength = data & 0x3F;
			uint8_t colorIndex = buffer[offset++];
			for ( int i = 0; i < runLength && dest < indices.size(); ++i ) {
				indices[dest++] = colorIndex;
			}
		} else {
			indices[dest++] = data;
		}
	}

	if ( buffer.size() >= offset + 769 && buffer[buffer.size() - 769] == 0x0C ) {
		paletteData = &buffer[buffer.size() - 768];
	}
	if ( !paletteData ) {
		return false;
	}

	image.pixels.resize(width * height * 4);
	for ( int y = 0; y < height; ++y ) {
		for ( int x = 0; x < width; ++x ) {
			uint8_t index = indices[y * bytesPerLine + x];
			int outIdx = (y * width + x) * 4;

			if ( index == 0 ) {
				image.pixels[outIdx + 0] = 0;
				image.pixels[outIdx + 1] = 0;
				image.pixels[outIdx + 2] = 0;
				image.pixels[outIdx + 3] = 0;
			} else {
				image.pixels[outIdx + 0] = paletteData[index * 3 + 0];
				image.pixels[outIdx + 1] = paletteData[index * 3 + 1];
				image.pixels[outIdx + 2] = paletteData[index * 3 + 2];
				image.pixels[outIdx + 3] = 255;
			}
		}
	}

	image.size = { width, height };
	image.channels = 4;
	image.bpp = 32;
	return true;
}

// a bitmap animation's frames, one after another as its layers: `name_.pcx`'s are name_00.pcx, name_01.pcx... beside it or in its txt16/ (the
// game's own, each with its palette); false none such
namespace {
	// a bitmap animation's frame by its number: its file read, false none such
	bool readFrame( const limen::stl::string& filename, int32_t i, limen::stl::vector<uint8_t>& buffer ) {
		const size_t slash = filename.find_last_of( '/' ) + 1, dot = filename.find_last_of( '.' );
		if ( dot == limen::stl::string::npos || dot < slash ) return false;
		const auto directory = filename.substr( 0, slash ), name = FMT_FORMAT( "{}{:02}.pcx", filename.substr( slash, dot - slash ), i );
		buffer.clear();
		for ( const auto& path : { directory + "txt16/" + name, directory + name } ) if ( limen::io::exists( path ) && limen::io::readAsBuffer( buffer, path ) ) return true;
		return false;
	}
}
bool ext::lgs::frameInfo( const limen::stl::string& filename, size_t& frames, pod::Vector2ui& size ) {
	limen::stl::vector<uint8_t> buffer;
	frames = 0;
	for ( int32_t i = 0; i < 100 && ::readFrame( filename, i, buffer ); ++i ) {
		if ( i == 0 ) {
			if ( buffer.size() < 12 ) return false;
			uint16_t box[4]; memcpy( box, &buffer[4], 8 ); // (its window: x0, y0, x1, y1)
			size = { (uint32_t) ( box[2] - box[0] + 1 ), (uint32_t) ( box[3] - box[1] + 1 ) };
		}
		++frames;
	}
	return frames > 0;
}
bool ext::lgs::loadFrames( pod::Image& image, const limen::stl::string& filename ) {
	limen::stl::vector<uint8_t> buffer;
	size_t frames = 0;
	for ( int32_t i = 0; i < 100; ++i ) {
		if ( !::readFrame( filename, i, buffer ) ) break;
		pod::Image frame;
		if ( !ext::lgs::loadPcx( frame, buffer, NULL ) ) break;
		if ( frames == 0 ) { image = frame; image.pixels.clear(); }
		else if ( frame.size.x != image.size.x || frame.size.y != image.size.y ) break;
		image.pixels.insert( image.pixels.end(), frame.pixels.begin(), frame.pixels.end() );
		++frames;
	}
	image.layers = std::max<size_t>( 1, frames );
	return frames > 0;
}

// read alone (limen::asset::load<pod::Image>): with a family's palette when asked for (`file.pcx#<family>`), else its own; `file.pcx#frames` its
// animation's frames (ext::lgs::loadFrames), else itself
static limen::init::Registration lgsImageLoaders( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "pcx" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		if ( payload.selector == "frames" && ext::lgs::loadFrames( image, payload.filename ) ) return true;
		limen::stl::vector<uint8_t> buffer, palette;
		if ( !limen::io::readAsBuffer( buffer, payload.filename ) ) return false;
		if ( !payload.selector.empty() && payload.selector != "frames" ) ext::lgs::loadPalette( payload.selector, palette );
		return ext::lgs::loadPcx( image, buffer, palette.empty() ? NULL : palette.data() );
	} );
}, []{ limen::asset::unregisterLoader( { "pcx" }, TYPE_HASH( pod::Image ) ); } );
#endif