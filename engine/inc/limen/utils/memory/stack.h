#pragma once

#include <limen/config.h>
#include "./allocator.h"
#include "./deque.h"

#include <stack>

namespace limen {
	namespace stl {
		template<
			class T,
			class Container = limen::stl::deque<T>
		>
		using stack = std::stack<T, Container>;
	}
}