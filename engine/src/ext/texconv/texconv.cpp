// Modified from https://github.com/tvspelsfreak/texconv

#include <limen/config.h>
#if LIMEN_USE_DC_TEXCONV

#include <fstream>
#include <algorithm>
#include <limen/utils/io/file.h>

#include <texconv/common.h>
#include <texconv/palette.h>
#include <texconv/imagecontainer.h>

#include <limen/ext/texconv/texconv.h>

#include <limen/utils/memory/vector_stream.h>
#include <limen/utils/io/vfs.h>

namespace {
	limen::stl::unordered_map<limen::stl::string,int> formats = {
		{"ARGB1555",PIXELFORMAT_ARGB1555},
		{"RGB565",  PIXELFORMAT_RGB565},
		{"ARGB4444",PIXELFORMAT_ARGB4444},
		{"YUV422",  PIXELFORMAT_YUV422},
		{"BUMPMAP", PIXELFORMAT_BUMPMAP},
		{"PAL4BPP", PIXELFORMAT_PAL4BPP},
		{"PAL8BPP", PIXELFORMAT_PAL8BPP}
	};

	Image convert(const pod::Image& image) {
		auto size = image.size;
		auto& pixels = image.pixels;

		limen::stl::vector<RGBA> buffer(size.x * size.y);

		for ( auto i = 0; i < buffer.size(); ++i ) {
			buffer[i] = RGBA{
				pixels[i * 4 + 0],
				pixels[i * 4 + 1],
				pixels[i * 4 + 2],
				pixels[i * 4 + 3]
			};
		}

		return Image{ size.x, size.y, std::move(buffer) };
	}

	pod::Image convert(const Image& image) {
		auto width = image.width();
		auto height = image.height();
		auto& pixels = image.pixels();

		pod::Image out;
		out.pixels.reserve(width * height * 4);

		for (auto& pixel : pixels) {
			out.pixels.emplace_back(pixel.r);
			out.pixels.emplace_back(pixel.g);
			out.pixels.emplace_back(pixel.b);
			out.pixels.emplace_back(pixel.a);
		}

		return out;
	}
}

limen::stl::string ext::texconv::dreamcastFormat( const pod::Image& image, bool lightmap ) {
	if ( lightmap ) return "RGB565";
	const auto& pixels = image.pixels;
	if ( image.channels == 4 && image.bpp == 32 ) for ( size_t i = 3; i < pixels.size(); i += 4 ) if ( pixels[i] != 0xFF ) return "ARGB4444";
	return "RGB565";
}
pod::Dtex ext::texconv::dreamcast( const pod::Image& image, bool lightmap ) {
	pod::Image img = image;
	if ( lightmap ) {
		// (RGBE to what is drawn: Reinhard, then gamma)
		auto* pixels = (pod::Vector4ub*) img.pixels.data();
		const auto& s = img.size;
		for ( size_t p = 0; p < (size_t) s.x * s.y; ++p ) {
			auto& pixel = pixels[p];
			if ( pixel.w == 0 ) { pixel = { 0, 0, 0, 255 }; continue; }
			const float mult = std::exp2( (float) pixel.w - 128.0f );
			auto linear = pod::Vector3f{ (float) pixel.x, (float) pixel.y, (float) pixel.z } * mult / 255.0f;
			FOR_EACH( 3, { linear[i] = linear[i] / ( 1 + linear[i] ); });
			linear = limen::vector::pow( limen::vector::clamp( linear, 0.0f, 1.0f ), 1.0f / 2.2f ) * 255.0f;
			pixel = { (uint8_t) linear.x, (uint8_t) linear.y, (uint8_t) linear.z, 255 };
		}
	}
	img = limen::image::scale( img, dreamcastSize( image, lightmap ), "linear" );
	return convert( img, dreamcastFormat( img, lightmap ), lightmap ? 0 : 1 );
}
pod::Dtex ext::texconv::convert(  const pod::Image& _image, const limen::stl::string& _format, int compress ) {
	pod::TextureOptions opts; // temp cringe

	pod::Dtex dtex;
	limen::stl::vector_stream out(dtex.imageData);

	auto format = _format;

	// automatically deduce best format (for now just pick ARGB4444 if there's transparency)
	if ( format == "auto" ) {
		format = "RGB565";
		auto& pixels = _image.pixels;
		for ( auto i = 0; i < pixels.size(); i += 4 ) {
			if ( pixels[i+3] == 0xFF ) continue;
			format = "ARGB4444";
			break;
		}

		opts.compress = true; // to mimic my script since flags for compression
	}
	if ( compress >= 0 ) opts.compress = compress > 0;

	int pixFmt = -1;
	auto it = ::formats.find( format );
	if ( it != ::formats.end() ) pixFmt = it->second;
	if ( pixFmt == -1 ){
		LIMEN_MSG_ERROR( "Unsupported format: {}", format );
		return dtex;
	}

	int textureType = ( pixFmt << PIXELFORMAT_SHIFT );
	if ( opts.mipmap ) textureType |= FLAG_MIPMAPPED;
	if ( opts.compress ) textureType |= FLAG_COMPRESSED;
	if ( opts.stride ) textureType |= ( FLAG_STRIDED | FLAG_NONTWIDDLED );

	int filter = ( isPaletted( textureType ) || opts.nearest ) ? 0 : 1;
	if ( opts.bilinear ) filter = 1;

	Image image = ::convert( _image );
	ImageContainer images;
	if ( !images.load( {image}, textureType, filter ) ) return dtex;

	if ( textureType & FLAG_STRIDED ){
		int stride = images.width() / 32;
		textureType |= stride;
	}

	int expectedSize = writeTextureHeader( out, images.width(), images.height(), textureType );
	auto before = out.tellp();

	if ( isPaletted( textureType ) ){
		auto palette = convertPaletted( out, images, textureType );
		dtex.paletteData = palette.encode();
	} else {
		convert16BPP( out, images, textureType );
	}

	auto after = out.tellp();
	int padding = expectedSize - ( (int) after - (int) before );
	if ( padding > 0 ){
		writeZeroes( out, padding );
	}

	return dtex;
}

bool LIMEN_API ext::texconv::save( const pod::Dtex& dtex, const limen::stl::string& _filename, bool preview ) {
	limen::stl::string filename = limen::io::remove_extension( _filename );
	limen::stl::string outputFilename = filename + ".dtex";
	limen::stl::string paletteFilename = filename + ".pal";
	limen::stl::string previewFilename = filename + ".preview.png";

	if ( !dtex.imageData.empty() ) {
		limen::io::write( outputFilename, dtex.imageData );
	}
	if ( !dtex.paletteData.empty() ) {
		limen::io::write( paletteFilename, dtex.paletteData );
	}

	if ( preview ) {
		generatePreview( outputFilename, paletteFilename, previewFilename, "" );
	}

	return true;
}
bool LIMEN_API ext::texconv::save( const pod::Dtex& dtex, limen::stl::vector<uint8_t>& buffer ) {
	size_t totalSize = dtex.imageData.size() + dtex.paletteData.size();
	buffer.reserve(buffer.size() + totalSize);

	if ( !dtex.imageData.empty() ) {
		buffer.insert( buffer.end(), dtex.imageData.begin(), dtex.imageData.end() );
	}

	if ( !dtex.paletteData.empty() ) {
		buffer.insert( buffer.end(), dtex.paletteData.begin(), dtex.paletteData.end() );
	}

	return true;
}

// maintains original main()
bool ext::texconv::convert(  const pod::TextureOptions& opts  ) {
	if ( opts.input.empty() ) {
		LIMEN_MSG_ERROR( "No input file(s) specified" );
		return false;
	}
	if ( opts.output.empty() ) {
		LIMEN_MSG_ERROR( "No output file specified" );
		return false;
	}

	int pixFmt = -1;
	auto it = ::formats.find( opts.format );
	if ( it != ::formats.end() ) pixFmt = it->second;
	if ( pixFmt == -1 ){
		LIMEN_MSG_ERROR( "Unsupported format: {}", opts.format );
		return false;
	}

	limen::stl::string palFile = opts.output + ".pal";

	int textureType = ( pixFmt << PIXELFORMAT_SHIFT );
	if ( opts.mipmap ) textureType |= FLAG_MIPMAPPED;
	if ( opts.compress ) textureType |= FLAG_COMPRESSED;
	if ( opts.stride ) textureType |= ( FLAG_STRIDED | FLAG_NONTWIDDLED );

	int filter = ( isPaletted( textureType ) || opts.nearest ) ? 0 : 1;
	if ( opts.bilinear ) filter = 1;

	ImageContainer images;
	if ( !images.load( {opts.input}, textureType, filter ) ) return false;

	if ( textureType & FLAG_STRIDED ){
		int stride = images.width() / 32;
		textureType |= stride;
	}

	std::ofstream out( opts.output, std::ios::binary );
	if ( !out.is_open() ){
		LIMEN_MSG_ERROR( "Failed to open output file {}", opts.output );
		return false;
	}

	int expectedSize = writeTextureHeader( out, images.width(), images.height(), textureType );
	auto before = out.tellp();

	if ( isPaletted( textureType ) ){
		convertPaletted( out, images, textureType, palFile );
	} else {
		convert16BPP( out, images, textureType );
	}

	auto after = out.tellp();
	int padding = expectedSize - ( (int) after - (int) before );
	if ( padding > 0 ){
		writeZeroes( out, padding );
		LIMEN_MSG_INFO( "Added {} padding bytes", padding );
	}
	out.close();
	LIMEN_MSG_INFO( "Wrote texture {}", opts.output );

	// Preview & Code usage
	if ( !opts.previewFile.empty() || ( !opts.codeUsageFile.empty() && ( textureType & FLAG_COMPRESSED ) )  ){
		if (  generatePreview( opts.output, palFile, opts.previewFile, opts.codeUsageFile )  ){
			if ( !opts.previewFile.empty() ) LIMEN_MSG_INFO( "Saved preview {}", opts.previewFile );
			if ( !opts.codeUsageFile.empty() ) LIMEN_MSG_INFO( "Saved code usage {}", opts.codeUsageFile );
		} else {
			if ( !opts.previewFile.empty() ) LIMEN_MSG_ERROR( "Failed to save preview {}", opts.previewFile );
			if ( !opts.codeUsageFile.empty() ) LIMEN_MSG_ERROR( "Failed to save code usage {}", opts.codeUsageFile );
			return false;
		}
	}

	return true;
}
#endif