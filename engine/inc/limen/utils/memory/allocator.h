#pragma once

#include <limen/config.h>
#include <cstddef>
#include <new>
#include <type_traits>

#define LIMEN_MEMORYPOOL_USE_ALLOCATOR 1
#define LIMEN_MEMORYPOOL_OVERRIDE_DEFAULT 1
#if __clang__
	#define LIMEN_MEMORYPOOL_OVERRIDE_NEW_DELETE 0
#else
	#define LIMEN_MEMORYPOOL_OVERRIDE_NEW_DELETE  1
#endif

namespace limen {
	namespace allocator {
		void LIMEN_API override( bool state );

		void* LIMEN_API allocate( size_t n );
		void  LIMEN_API deallocate( void* p, size_t n = 0 );

		void* LIMEN_API malloc_m( size_t n );
		void  LIMEN_API free_m( void* p, size_t n = 0 );

		// for a type aligned past what malloc keeps: n bytes on an `alignment` boundary (a power of two), the place they were taken from kept just before them
		void* LIMEN_API allocate( size_t n, size_t alignment );
		void  LIMEN_API deallocate( void* p, size_t n, size_t alignment );
		void* LIMEN_API malloc_m( size_t n, size_t alignment );
		void  LIMEN_API free_m( void* p, size_t n, size_t alignment );
	}
	template <class T> constexpr bool overaligned = alignof(T) > alignof(std::max_align_t);

	template <class T>
	struct Allocator {
		typedef T value_type;
		typedef std::true_type propagate_on_container_swap;
		typedef std::true_type propagate_on_container_move_assignment;
		typedef std::true_type is_always_equal;

		Allocator() = default;
		template <class U> constexpr Allocator( const Allocator<U>& ) noexcept {}

		T* allocate( size_t n ) {
			if constexpr ( limen::overaligned<T> ) return static_cast<T*>( limen::allocator::allocate( n * sizeof(T), alignof(T) ) );
			void* p = limen::allocator::allocate( n * sizeof(T) );
			return static_cast<T*>(p);
		}

		void deallocate( T* p, size_t n ) noexcept {
			if constexpr ( limen::overaligned<T> ) return limen::allocator::deallocate( p, n * sizeof(T), alignof(T) );
			limen::allocator::deallocate( p, n * sizeof(T) );
		}
	};

	template <class T, class U>
	bool operator==( const limen::Allocator<T>&, const limen::Allocator<U>& ) { return true; }

	template <class T, class U>
	bool operator!=( const limen::Allocator<T>&, const limen::Allocator<U>& ) { return false; }

	// will never ever use the pool
	template <class T>
	struct Mallocator {
		typedef T value_type;
		typedef std::true_type propagate_on_container_swap;
		typedef std::true_type propagate_on_container_move_assignment;
		typedef std::true_type is_always_equal;

		Mallocator() = default;
		template <class U> constexpr Mallocator( const Mallocator<U>& ) noexcept {}

		T* allocate( size_t n ) {
			if constexpr ( limen::overaligned<T> ) return static_cast<T*>( limen::allocator::malloc_m( n * sizeof(T), alignof(T) ) );
			void* p = limen::allocator::malloc_m( n * sizeof(T) );
			return static_cast<T*>( p );
		}

		void deallocate(T* p, size_t n) noexcept {
			if constexpr ( limen::overaligned<T> ) return limen::allocator::free_m( p, n * sizeof(T), alignof(T) );
			limen::allocator::free_m( p, n * sizeof(T) );
		}
	};

	template <class T, class U>
	bool operator==(const limen::Mallocator<T>&, const limen::Mallocator<U>&) { return true; }

	template <class T, class U>
	bool operator!=(const limen::Mallocator<T>&, const limen::Mallocator<U>&) { return false; }
}