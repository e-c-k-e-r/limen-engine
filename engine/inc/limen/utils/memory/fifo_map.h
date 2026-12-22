#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <nlohmann/fifo_map.hpp>

namespace limen {
	namespace stl {
		template<
			class Key,
			class T,
			class Compare = nlohmann::fifo_map_compare<Key>,
		#if LIMEN_MEMORYPOOL_USE_ALLOCATOR
			class Allocator = limen::Allocator<std::pair<const Key, T>>
		#else
			class Allocator = std::allocator<std::pair<const Key, T>>
		#endif
		>
		using fifo_map = nlohmann::fifo_map<Key, T, Compare, Allocator>;
	}
}