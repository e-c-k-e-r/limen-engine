#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <map>

namespace limen {
	namespace stl {
		template<
			class Key,
			class T,
			class Compare = std::less<Key>,
		#if LIMEN_MEMORYPOOL_USE_ALLOCATOR
			class Allocator = limen::Allocator<std::pair<const Key, T>>
		#else
			class Allocator = std::allocator<std::pair<const Key, T>>
		#endif
		>
		using map = std::map<Key, T, Compare, Allocator>;
	}
}