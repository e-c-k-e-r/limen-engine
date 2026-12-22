#pragma once

#include <limen/config.h>

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <stdint.h>

namespace limen {
	namespace base64 {
		LIMEN_API limen::stl::string encode( const uint8_t*, std::size_t );
		LIMEN_API limen::stl::vector<uint8_t> decode( const limen::stl::string& );

		template<typename T>
		limen::stl::string encode( const T& input ) {
			return encode( (const uint8_t*) &input[0], input.size() * sizeof( input[0] ) );
		}
		template<typename T>
		limen::stl::vector<uint8_t> decode( const T& input ) {
			return decode( (const uint8_t*) &input[0], input.size() * sizeof( input[0] ) );
		}
	}
	namespace string {
		namespace base64 {
			LIMEN_API limen::stl::string encode( const limen::stl::string& );
			LIMEN_API limen::stl::string decode( const limen::stl::string& );
		}
	}
}