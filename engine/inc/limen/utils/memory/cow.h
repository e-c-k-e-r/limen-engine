#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <atomic>
#include <memory>
#include <utility>

namespace limen {
	namespace stl {
		// copy-on-write holder: a reader takes an immutable snapshot (one atomic load + refcount, ~5 ns) while a writer publishes a replacement
		// take ONE snapshot and use it
		template<typename T>
		class cow {
		public:
			typedef std::shared_ptr<const T> snapshot_t;

			cow() : m_pointer( std::allocate_shared<const T>( limen::Allocator<T>() ) ) {}
			explicit cow( const T& value ) : m_pointer( std::allocate_shared<const T>( limen::Allocator<T>(), value ) ) {}
			explicit cow( T&& value ) : m_pointer( std::allocate_shared<const T>( limen::Allocator<T>(), std::move( value ) ) ) {}

			cow( const cow& ) = delete;
			cow& operator=( const cow& ) = delete;

			// the current value; stays valid and unchanged for as long as the caller holds it
			snapshot_t snapshot() const { return m_pointer.load( std::memory_order_acquire ); }

			// replace the value; snapshots already handed out keep the old one alive until they are dropped
			void publish( snapshot_t next ) { m_pointer.store( std::move( next ), std::memory_order_release ); }
			void publish( T&& value ) { this->publish( snapshot_t( std::allocate_shared<const T>( limen::Allocator<T>(), std::move( value ) ) ) ); }

			// copy the current value, let `mutate` change the copy, publish it
			template<typename F>
			void update( F&& mutate ) {
				auto next = std::allocate_shared<T>( limen::Allocator<T>(), *this->snapshot() );
				mutate( *next );
				this->publish( snapshot_t( std::move( next ) ) );
			}

		private:
			std::atomic<snapshot_t> m_pointer;
		};
	}
}
