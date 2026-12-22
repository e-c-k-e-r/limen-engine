#pragma once

#include <limen/config.h>

namespace pod {
	template<typename T>
	struct LIMEN_API Resolvable {
		size_t uid = 0;
		T* pointer = NULL;

		pod::Resolvable<T>& operator=( const T& t ) {
			this->pointer = &t;
			return *this;
		}
		operator bool() const {
			return uid || pointer;
		}
	};
}