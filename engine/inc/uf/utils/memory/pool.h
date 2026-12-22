#pragma once

#include <uf/config.h>
#include <stdint.h>
#include <vector>
#include <uf/utils/memory/string.h>
#include <mutex>

#define UF_MEMORYPOOL_MUTEX 1
#define UF_MEMORYPOOL_INVALID_MALLOC 1
#define UF_MEMORYPOOL_INVALID_FREE 1

#define UF_MEMORYPOOL_CACHED_ALLOCATIONS 0
#define UF_MEMORYPOOL_STORE_ORPHANS 0

#define UF_MAX_BUCKETS 4096 // E.g., 16, 32, 64, 128, 256, 512, 1024, 2048 bytes

namespace pod {
	struct UF_API Userdata;

	struct UF_API Allocation {
		size_t size = 0;
		uintptr_t pointer = 0;
	};
}

namespace uf {
	// a pool owns an arena and the lock that guards it; operations are in uf::memory_pool
	class UF_API MemoryPool {
	public:
		// in order of complexity
		enum Strategy {
			LINEAR,
			POOL,
			SEGREGATED,
			BUDDY
		};

		void* memory = nullptr;
		size_t capacity = 0;
		size_t used = 0;

		Strategy strategy = Strategy::BUDDY;
		union State {
			struct {
				size_t offset;
			} linear;
			struct {
				void* freeListHead;
				size_t fixedChunkSize;
			} pool;
			struct {
				void* freeListHeads[UF_MAX_BUCKETS];
				size_t offset;
				size_t minChunkSize;
			} segregated;
			struct {
				void* freeLists[32];
				uint8_t* splitBlockBitset;
				uint8_t* freeBlockBitset;
				size_t maxLevel;
				size_t minBlockSize;
			} buddy;
		} state;

	#if UF_MEMORYPOOL_MUTEX
		std::mutex mutex;
	#endif
	#if UF_MEMORYPOOL_STORE_ORPHANS
		typedef std::vector<pod::Allocation, uf::Mallocator<pod::Allocation>> allocations_t;
		allocations_t orphaned;
	#endif

		MemoryPool( size_t = 0 );
		~MemoryPool();

		inline size_t size() const;
		inline size_t allocated() const;
		inline uf::stl::string stats( bool readable = false ) const;
		inline void initialize( size_t size, MemoryPool::Strategy = MemoryPool::Strategy::BUDDY, size_t = 0 );
		inline void destroy();

		inline pod::Allocation allocate( size_t size );
		inline void* alloc( size_t size );
		inline bool exists( void* data, size_t size = 0 );
		inline bool free( void* data, size_t size );

		template<typename T> inline T& alloc( const T& data = T() );
		template<typename T> inline pod::Allocation allocate( const T& data = T() );
		template<typename T> inline bool exists( const T& data = T() );
		template<typename T> inline bool free( const T& data = T() );
	};
}

namespace uf {
	namespace memory_pool {
		extern UF_API bool subPool;
		extern UF_API uint8_t alignment;

		size_t UF_API size( const MemoryPool& );
		size_t UF_API allocated( const MemoryPool& );
		uf::stl::string UF_API stats( const MemoryPool&, bool readable = false );
		void UF_API initialize( MemoryPool&, size_t, MemoryPool::Strategy = MemoryPool::Strategy::BUDDY, size_t = 0 );
		void UF_API destroy( MemoryPool& );

		pod::Allocation UF_API allocate( MemoryPool&, size_t, size_t alignment = uf::memory_pool::alignment );
		void* UF_API alloc( MemoryPool&, size_t, size_t alignment = uf::memory_pool::alignment );

		bool UF_API exists( MemoryPool&, void*, size_t = 0 );
		bool UF_API free( MemoryPool&, void*, size_t = 0 );

		template<typename T> T& alloc( MemoryPool&, const T& = T() );
		template<typename T> pod::Allocation allocate( MemoryPool&, const T& = T() );
		template<typename T> bool exists( MemoryPool&, const T& = T() );
		template<typename T> bool free( MemoryPool&, const T& = T() );

		extern UF_API MemoryPool global;
	}
}

#include "pool.inl"
