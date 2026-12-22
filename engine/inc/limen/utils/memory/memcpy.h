#pragma once
#include <cstring>

#if LIMEN_ENV_DREAMCAST
	#include <dc/sq.h>
	#include <kos/cache.h>
#endif

namespace limen {
	namespace stl {
		inline void* memcpy(void* dest, const void* src, size_t n) {
		#if LIMEN_ENV_DREAMCAST
			// whole lines through the store queues, which write memory past the cache: what it holds of them is let go first, else reads find the
			// bytes from before and a dirty line written back puts them back
			if ( n >= 64 ) {
				if (((uintptr_t)(dest) & 31) == 0 && (n & 31) == 0 && ((uintptr_t)(src) & 3) == 0) {
					dcache_inval_range( (uintptr_t) dest, n );
					return ::sq_cpy(dest, src, n);
				}
			}
		#endif
			return std::memcpy(dest, src, n);
		}
	}
}