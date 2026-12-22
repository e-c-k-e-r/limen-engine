#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>

namespace pod {
	struct LIMEN_API Image {
		typedef pod::Vector4ub pixel_t;
		typedef limen::stl::vector<pixel_t::type_t> container_t;

		limen::stl::string filename;
		pod::Image::container_t pixels;
		pod::Vector2ui size = {};
		size_t bpp = 8 * 4;
		size_t channels = 4;
		size_t format = 0;
		size_t layers = 1;
	};
}

namespace limen {
	namespace image {
		bool LIMEN_API open( pod::Image&, const limen::stl::string&, bool = true );
		bool LIMEN_API open( pod::Image&, const limen::stl::vector<uint8_t>&, const limen::stl::string&, bool = true );
		void LIMEN_API clear( pod::Image& );

		void LIMEN_API load( pod::Image&, const pod::Image::pixel_t::type_t* pointer, const pod::Vector2ui& size, size_t bpp, size_t channels, bool flip = false );
		void LIMEN_API load( pod::Image&, const pod::Image::container_t& container, const pod::Vector2ui& size, size_t bpp, size_t channels, bool flip = false );
		
		bool LIMEN_API save( const pod::Image&, const limen::stl::string& filename, bool flip = false ); // (encoded by its extension: .png, .jpg, .hdr)
		void LIMEN_API save( const pod::Image&, limen::stl::vector<uint8_t>&, bool flip = false, const limen::stl::string& format = "" ); // (format: "" by the image's own name's extension when it is one of those, else png)
		void LIMEN_API save( const pod::Image&, std::ostream& stream );

		pod::Image::pixel_t LIMEN_API at( pod::Image&, const pod::Vector2ui& at );
		limen::stl::string LIMEN_API hash( const pod::Image& );

		void LIMEN_API layers( pod::Image&, size_t );

		void LIMEN_API flip( pod::Image& );
		void LIMEN_API padToPowerOfTwo( pod::Image& );
		void LIMEN_API convert( pod::Image&, const limen::stl::string&, const limen::stl::string& = "rgba" );

		pod::Image LIMEN_API overlay( const pod::Image&, const pod::Image& top, const pod::Vector2ui& corner = {} );
		pod::Image LIMEN_API replace( const pod::Image&, const pod::Image::pixel_t& from, const pod::Image::pixel_t& to );
		pod::Image LIMEN_API crop( const pod::Image&, const pod::Vector2ui& start, const pod::Vector2ui& end );
		pod::Image LIMEN_API scale( const pod::Image&, const pod::Vector2ui& size, const limen::stl::string& = "nearest" );
		// halve each side (min 1), 2x2 mean, 8 bit channels only
		pod::Image LIMEN_API halve( const pod::Image& );
		void LIMEN_API decodeRGBE( pod::Image& ); // a lightmap's RGBE (4 channels of a byte) as colour to show: tone-mapped and gamma'd, in place
	}
}
