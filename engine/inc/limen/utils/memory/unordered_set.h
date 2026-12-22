#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <unordered_set>
#include "vector.h"

namespace limen {
	namespace stl {
		template<
			class Key,
			class Hash = std::hash<Key>,
			class KeyEqual = std::equal_to<Key>,
		#if LIMEN_MEMORYPOOL_USE_ALLOCATOR
			class Allocator = limen::Allocator<Key>
		#else
			class Allocator = std::allocator<Key>
		#endif
		>
		using unordered_set = std::unordered_set<Key, Hash, KeyEqual, Allocator>;
	}
}