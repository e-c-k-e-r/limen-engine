#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <deque>

namespace limen {
	namespace stl {
		template<
			class T,
		#if LIMEN_MEMORYPOOL_USE_ALLOCATOR
			class Allocator = limen::Allocator<T>
		#else
			class Allocator = std::allocator<T>
		#endif
		>
		using deque = std::deque<T, Allocator>;
	}
}