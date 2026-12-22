#pragma once

#include <limen/config.h>
#include <stdint.h>
#include <vector>
#include <limen/utils/memory/string.h>
#include <mutex>

#define LIMEN_MEMORYPOOL_MUTEX 1
#define LIMEN_MEMORYPOOL_INVALID_MALLOC 1
#define LIMEN_MEMORYPOOL_INVALID_FREE 1

#define LIMEN_MEMORYPOOL_CACHED_ALLOCATIONS 0
#define LIMEN_MEMORYPOOL_STORE_ORPHANS 0

#define LIMEN_MAX_BUCKETS 4096 // E.g., 16, 32, 64, 128, 256, 512, 1024, 2048 bytes

namespace pod {
	struct LIMEN_API Userdata;

	struct LIMEN_API Allocation {
		size_t size = 0;
		uintptr_t pointer = 0;
	};
}

namespace limen {
	// a pool owns an arena and the lock that guards it; operations are in limen::memory_pool
	class LIMEN_API MemoryPool {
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
				void* freeListHeads[LIMEN_MAX_BUCKETS];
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

	#if LIMEN_MEMORYPOOL_MUTEX
		std::mutex mutex;
	#endif
	#if LIMEN_MEMORYPOOL_STORE_ORPHANS
		typedef std::vector<pod::Allocation, limen::Mallocator<pod::Allocation>> allocations_t;
		allocations_t orphaned;
	#endif

		MemoryPool( size_t = 0 );
		~MemoryPool();
	};
}

namespace limen {
	namespace memory_pool {
		extern LIMEN_API bool subPool;
		extern LIMEN_API uint8_t alignment;

		size_t LIMEN_API size( const MemoryPool& );
		size_t LIMEN_API allocated( const MemoryPool& );
		limen::stl::string LIMEN_API stats( const MemoryPool&, bool readable = false );
		void LIMEN_API initialize( MemoryPool&, size_t, MemoryPool::Strategy = MemoryPool::Strategy::BUDDY, size_t = 0 );
		void LIMEN_API destroy( MemoryPool& );

		pod::Allocation LIMEN_API allocate( MemoryPool&, size_t, size_t alignment = limen::memory_pool::alignment );
		void* LIMEN_API alloc( MemoryPool&, size_t, size_t alignment = limen::memory_pool::alignment );

		bool LIMEN_API exists( MemoryPool&, void*, size_t = 0 );
		bool LIMEN_API free( MemoryPool&, void*, size_t = 0 );

		template<typename T> T& alloc( MemoryPool&, const T& = T() );
		template<typename T> pod::Allocation allocate( MemoryPool&, const T& = T() );
		template<typename T> bool exists( MemoryPool&, const T& = T() );
		template<typename T> bool free( MemoryPool&, const T& = T() );

		extern LIMEN_API MemoryPool global;
	}
}

#include "pool.inl"
