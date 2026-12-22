#pragma once

#include <limen/config.h>

#include <limen/utils/memory/vector.h>
#include <stdint.h>
#include <limits>

namespace pod {
	template<typename T, typename U = uint16_t>
	struct RLE {
		typedef limen::stl::vector<pod::RLE<T,U>> string_t;
		typedef U length_t;
		typedef T value_t;
		U length;
		T value;
	};
}

namespace limen {
	namespace rle {
		template<typename T, typename U = uint16_t>
		typename pod::RLE<T,U>::string_t encode( const limen::stl::vector<T>& );

		template<typename T, typename U = uint16_t>
		limen::stl::vector<T> decode( const limen::stl::vector<pod::RLE<T,U>>& );
	}
}

#include "rle.inl"

/*
namespace pod {
	struct RLE {
		typedef limen::stl::vector<pod::RLE> string_t;
		uint16_t length;
		uint16_t value;
	};
}

namespace limen {
	namespace rle {
		LIMEN_API pod::RLE::string_t encode( const limen::stl::vector<uint16_t>& );
		LIMEN_API limen::stl::vector<uint16_t> decode( const pod::RLE::string_t& );

		LIMEN_API pod::RLE::string_t wrap( const limen::stl::vector<uint16_t>& );
		LIMEN_API limen::stl::vector<uint16_t> unwrap( const pod::RLE::string_t& );
	}
}
*/