#pragma once

#include <limen/config.h>
#include "./allocator.h"
#include "./deque.h"

#include <queue>

namespace limen {
	namespace stl {
		template<
			class T,
			class Container = limen::stl::deque<T>
		>
		using queue = std::queue<T, Container>;
	}
}