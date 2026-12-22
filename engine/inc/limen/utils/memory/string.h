#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <string>
#include <string_view>

// strings with custom allocators really do not play nice with existing libraries
namespace limen {
	namespace stl {
		template<
			class CharT,
			class Traits = std::char_traits<CharT>,
			class Allocator = std::allocator<CharT>
		>
		using basic_string = std::basic_string<CharT, Traits, Allocator>;
		using string = limen::stl::basic_string<char>;

		template<
			class CharT,
			class Traits = std::char_traits<CharT>
		>
		using basic_string_view = std::basic_string_view<CharT, Traits>;
		using string_view = limen::stl::basic_string_view<char>;

		template<
			class CharT,
			class Traits = std::char_traits<CharT>,
			class Allocator = std::allocator<CharT>
		>
		using basic_stringstream = std::basic_stringstream<CharT, Traits, Allocator>;
		using stringstream = limen::stl::basic_stringstream<char>;
	}
}