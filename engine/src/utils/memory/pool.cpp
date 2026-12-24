#include <limen/utils/memory/pool.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/alignment.h>
#include <limen/utils/memory/allocator.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/userdata/userdata.h>

#include <cstring>
#include <sstream>
#include <limen/ext/json/json.h>
#include <limen/utils/thread/perthread.h>

// ASAN can't see blocks inside a pool (one big malloc) so under -fsanitize=address the pool poisons freed blocks itself
// its own functions keep free lists inside freed blocks so they are exempt from instrumentation
#if defined(__SANITIZE_ADDRESS__)
	#include <sanitizer/asan_interface.h>
	#define LIMEN_POOL_POISON( p, n ) ASAN_POISON_MEMORY_REGION( (void*) (p), (n) )
	#define LIMEN_POOL_UNPOISON( p, n ) ASAN_UNPOISON_MEMORY_REGION( (void*) (p), (n) )
	#define LIMEN_POOL_NO_ASAN __attribute__((no_sanitize("address")))
#else
	#define LIMEN_POOL_POISON( p, n )
	#define LIMEN_POOL_UNPOISON( p, n )
	#define LIMEN_POOL_NO_ASAN
#endif

// bookkeeping validator: every live block with its stack, reports double free, wild pointer, wrong size
#if defined(__SANITIZE_ADDRESS__) && !defined(LIMEN_POOL_TRACK) && LIMEN_ENV_LINUX
	#define LIMEN_POOL_TRACK 1
#endif
#if LIMEN_POOL_TRACK
#include <map>
#include <cstdio>
#include <execinfo.h>
namespace {
	struct LiveBlock { size_t requested; size_t block; int frames; void* stack[12]; };
	std::mutex trackMutex;
	std::map<std::pair<const void*, uintptr_t>, LiveBlock>& liveBlocks() {
		static auto* blocks = new std::map<std::pair<const void*, uintptr_t>, LiveBlock>;
		return *blocks;
	}
	void trackReport( const char* what, const void* pool, uintptr_t pointer, size_t a, size_t b, const LiveBlock* other ) {
		static int reports = 0;
		if ( ++reports > 24 ) return;
		fprintf( stderr, "[POOLCHECK] %s: pool=%p ptr=%p sizes=%zu/%zu\n", what, pool, (void*) pointer, a, b );
		void* now[16]; int n = backtrace( now, 16 );
		fprintf( stderr, "[POOLCHECK]  here:\n" ); backtrace_symbols_fd( now, n, 2 );
		if ( other ) {
			fprintf( stderr, "[POOLCHECK]  other block ptr size %zu (block %zu), allocated at:\n", other->requested, other->block );
			backtrace_symbols_fd( other->stack, other->frames, 2 );
		}
	}
	// a free block must lie in the pool on a block boundary, report what's in it if not
	LIMEN_POOL_NO_ASAN void trackCheckFreeBlock( const limen::MemoryPool& pool, void* block, size_t level ) {
		auto valid = [&]( void* p ) {
			uintptr_t base = (uintptr_t) pool.memory, a = (uintptr_t) p;
			return a >= base && a < base + pool.capacity && ((a - base) % pool.state.buddy.minBlockSize) == 0;
		};
		if ( !valid( block ) ) {
			fprintf( stderr, "[POOLCHECK] free list head for level %zu is not a valid block: %p (pool=%p base=%p size=%zu min=%zu)\n", level, block, (const void*) &pool, pool.memory, pool.capacity, pool.state.buddy.minBlockSize );
			return;
		}
		void* next = *reinterpret_cast<void**>( block );
		if ( next != nullptr && !valid( next ) ) {
			fprintf( stderr, "[POOLCHECK] free block %p (level %zu, pool=%p base=%p) has a corrupt next pointer %p\n  first 64 bytes:", block, level, (const void*) &pool, pool.memory, next );
			for ( int i = 0; i < 64; ++i ) fprintf( stderr, "%s%02x", (i % 16) ? " " : "\n   ", ((unsigned char*) block)[i] );
			fprintf( stderr, "\n  as ascii: '%.16s'\n", (const char*) block );
			void* now[16]; int n = backtrace( now, 16 ); backtrace_symbols_fd( now, n, 2 );
			// is anything alive overlapping this block?
			std::lock_guard<std::mutex> lock( trackMutex );
			auto& blocks = liveBlocks();
			auto it = blocks.upper_bound( std::make_pair( (const void*) &pool, (uintptr_t) block ) );
			if ( it != blocks.begin() ) {
				--it;
				if ( it->first.first == (const void*) &pool && it->first.second <= (uintptr_t) block && (uintptr_t) block < it->first.second + it->second.block ) {
					fprintf( stderr, "[POOLCHECK]  this free block lies inside a LIVE allocation at %p (size %zu), allocated at:\n", (void*) it->first.second, it->second.requested );
					backtrace_symbols_fd( it->second.stack, it->second.frames, 2 );
				}
			}
		}
	}
	void trackAllocate( const limen::MemoryPool& pool, uintptr_t pointer, size_t requested, size_t block ) {
		std::lock_guard<std::mutex> lock( trackMutex );
		auto& blocks = liveBlocks();
		auto key = std::make_pair( (const void*) &pool, pointer );
		auto next = blocks.lower_bound( key );
		if ( next != blocks.end() && next->first.first == key.first && next->first.second < pointer + block ) trackReport( "allocation overlaps a live block (above)", &pool, pointer, requested, block, &next->second );
		if ( next != blocks.begin() ) {
			auto prev = std::prev( next );
			if ( prev->first.first == key.first && prev->first.second + prev->second.block > pointer ) trackReport( "allocation overlaps a live block (below)", &pool, pointer, requested, block, &prev->second );
		}
		LiveBlock live{ requested, block, 0, {} };
		live.frames = backtrace( live.stack, 12 );
		blocks[key] = live;
	}
	void trackFree( const limen::MemoryPool& pool, uintptr_t pointer, size_t size ) {
		std::lock_guard<std::mutex> lock( trackMutex );
		auto& blocks = liveBlocks();
		auto it = blocks.find( std::make_pair( (const void*) &pool, pointer ) );
		if ( it == blocks.end() ) { trackReport( "free of a block that is not live (double free / wild pointer)", &pool, pointer, size, 0, nullptr ); return; }
		if ( pool.strategy != limen::MemoryPool::Strategy::POOL && it->second.requested != size ) trackReport( "free size differs from allocation size", &pool, pointer, it->second.requested, size, &it->second );
		blocks.erase( it );
	}
}
#else
	#define LIMEN_POOL_TRACK 0
#endif

#define LIMEN_MEMORYPOOL_TEST 0

namespace {
	inline size_t getBucketIndex( size_t size, size_t currentSize, size_t levels = LIMEN_MAX_BUCKETS - 1 ) {
		size_t index = 0;
		while ( currentSize < size && index < levels ) {
			currentSize <<= 1;
			index++;
		}
		return index;
	}
	inline size_t getTargetLevel( size_t size, size_t& currentSize, size_t levels = LIMEN_MAX_BUCKETS - 1 ) {
		size_t index = 0;
		while ( currentSize < size && index < levels ) {
			currentSize <<= 1;
			index++;
		}
		return index;
	}

	inline void* getBuddy(void* block, size_t blockSize, void* poolStart) {
		uintptr_t offset = (uintptr_t)block - (uintptr_t) poolStart; // offset from start of the pool
		uintptr_t buddyOffset = offset ^ blockSize; // XOR the offset with the block size to find the buddy's offset
		return (void*)((uintptr_t)poolStart + buddyOffset);
	}

	inline size_t getTreeNodeIndex(size_t offset, size_t level, size_t maxLevel, size_t minChunkSize) {
		size_t indexInLevel = offset / (minChunkSize << level);
		size_t firstIndexOfLevel = (1 << (maxLevel - level)) - 1;
		return firstIndexOfLevel + indexInLevel;
	}

	inline void setBit(uint8_t* bitset, size_t index) {
		bitset[index / 8] |= (1 << (index % 8));
	}
	inline void clearBit(uint8_t* bitset, size_t index) {
		bitset[index / 8] &= ~(1 << (index % 8));
	}
	inline bool getBit(uint8_t* bitset, size_t index) {
		return (bitset[index / 8] & (1 << (index % 8))) != 0;
	}

	// free blocks of a level are a doubly linked list through the blocks (next, prev), with a bit in freeBlockBitset
	// a free finds its buddy by that bit, not by walking the list
	inline size_t buddyNode( const limen::MemoryPool& pool, void* block, size_t level ) {
		return getTreeNodeIndex( (uintptr_t) block - (uintptr_t) pool.memory, level, pool.state.buddy.maxLevel, pool.state.buddy.minBlockSize );
	}
	LIMEN_POOL_NO_ASAN inline void buddyPush( limen::MemoryPool& pool, void* block, size_t level ) {
		void** links = reinterpret_cast<void**>( block );
		void* head = pool.state.buddy.freeLists[level];
		links[0] = head;
		links[1] = nullptr;
		if ( head ) reinterpret_cast<void**>( head )[1] = block;
		pool.state.buddy.freeLists[level] = block;
		setBit( pool.state.buddy.freeBlockBitset, buddyNode( pool, block, level ) );
	}
	LIMEN_POOL_NO_ASAN inline void buddyRemove( limen::MemoryPool& pool, void* block, size_t level ) {
		void** links = reinterpret_cast<void**>( block );
		void* next = links[0];
		void* prev = links[1];
		if ( prev ) reinterpret_cast<void**>( prev )[0] = next;
		else pool.state.buddy.freeLists[level] = next;
		if ( next ) reinterpret_cast<void**>( next )[1] = prev;
		clearBit( pool.state.buddy.freeBlockBitset, buddyNode( pool, block, level ) );
	}

	size_t subpoolSizes = 0;
}

bool limen::memory_pool::subPool = true;
uint8_t limen::memory_pool::alignment = 64;
limen::MemoryPool limen::memory_pool::global;

LIMEN_POOL_NO_ASAN void limen::memory_pool::initialize( limen::MemoryPool& pool, size_t size, limen::MemoryPool::Strategy strategy, size_t chunkSize ) {
	if ( size <= 0 ) return;
	if ( limen::memory_pool::size( pool ) > 0 ) limen::memory_pool::destroy( pool );
	// (a configured size or chunk the strategy cannot take: the nearest it can)
	if ( strategy == limen::MemoryPool::Strategy::BUDDY && ( size & ( size - 1 ) ) != 0 ) {
		size_t power = 1;
		while ( power * 2 <= size ) power *= 2;
		LIMEN_MSG_WARNING( "Memory pool: a buddy pool of {} bytes, not a power of two: {} bytes", size, power );
		size = power;
	}
	if ( strategy == limen::MemoryPool::Strategy::BUDDY && chunkSize && chunkSize < 2 * sizeof(void*) ) chunkSize = 2 * sizeof(void*);
	if ( strategy == limen::MemoryPool::Strategy::POOL && chunkSize < sizeof(void*) ) {
		LIMEN_MSG_WARNING( "Memory pool: a chunk of {} bytes: {}", chunkSize, sizeof(void*) );
		chunkSize = sizeof(void*);
	}
	if ( strategy == limen::MemoryPool::Strategy::POOL && chunkSize > size ) chunkSize = size; // (one chunk)

	pool.capacity = size;
	pool.strategy = strategy;
	if ( limen::memory_pool::subPool && &pool != &limen::memory_pool::global ) {
		subpoolSizes += size;
		pool.memory = limen::memory_pool::alloc( limen::memory_pool::global,  size );
	} else {
		pool.memory = limen::allocator::malloc_m( size );
	}
	LIMEN_ASSERT( pool.memory );

	switch ( pool.strategy ) {
		case limen::MemoryPool::Strategy::LINEAR: {
			pool.state.linear.offset = 0;
			break;
		}
		case limen::MemoryPool::Strategy::POOL: {
			LIMEN_ASSERT(chunkSize > 0 && chunkSize >= sizeof(void*));

			pool.state.pool.fixedChunkSize = chunkSize;
			pool.state.pool.freeListHead = pool.memory;

			size_t numChunks = size / chunkSize;
			uint8_t* ptr = static_cast<uint8_t*>(pool.memory);
			for (size_t i = 0; i < numChunks - 1; ++i) {
				void** currentChunk = reinterpret_cast<void**>(ptr + (i * chunkSize));
				*currentChunk = ptr + ((i + 1) * chunkSize);
			}
			void** lastChunk = reinterpret_cast<void**>(ptr + ((numChunks - 1) * chunkSize));
			*lastChunk = nullptr;
			break;
		}
		case limen::MemoryPool::Strategy::SEGREGATED: {
			LIMEN_ASSERT(chunkSize >= sizeof(void*));

			pool.state.segregated.minChunkSize = chunkSize;
			pool.state.segregated.offset = 0;
			for (int i = 0; i < LIMEN_MAX_BUCKETS; ++i) {
				pool.state.segregated.freeListHeads[i] = nullptr;
			}
			break;
		}
		case limen::MemoryPool::Strategy::BUDDY: {
			// to-do: pick a better fallback
			if ( !chunkSize ) chunkSize = 128;

			LIMEN_ASSERT(chunkSize >= 2 * sizeof(void*));
			LIMEN_ASSERT((size & (size - 1)) == 0); // is power of 2

			pool.state.buddy.minBlockSize = chunkSize;
			for (int i = 0; i < 32; ++i) pool.state.buddy.freeLists[i] = nullptr;

			// calculate max level
			size_t s = size;
			size_t maxLevel = 0;
			while ( s > chunkSize ) { s >>= 1; maxLevel++; }
			pool.state.buddy.maxLevel = maxLevel;


			// allocate a small bitset to track splits
			// to-do: make it at the end of the allocation instead
			size_t totalNodes = (1 << (maxLevel + 1)) - 1;
			size_t bitsetSize = (totalNodes + 7) / 8; // round up to nearest byte
			pool.state.buddy.splitBlockBitset = (uint8_t*) limen::allocator::malloc_m(bitsetSize);
			memset(pool.state.buddy.splitBlockBitset, 0, bitsetSize);
			pool.state.buddy.freeBlockBitset = (uint8_t*) limen::allocator::malloc_m(bitsetSize);
			memset(pool.state.buddy.freeBlockBitset, 0, bitsetSize);

			buddyPush( pool, pool.memory, maxLevel );
			break;
		}
		default: {
			LIMEN_EXCEPTION("invalid strategy: {}", pool.strategy);
			break;
		}
	}
	LIMEN_POOL_POISON( pool.memory, pool.capacity ); // everything starts out free
}
LIMEN_POOL_NO_ASAN void limen::memory_pool::destroy( limen::MemoryPool& pool ) {
	if ( limen::memory_pool::size( pool ) <= 0 || !pool.memory ) goto CLEAR;
	if ( limen::memory_pool::subPool && &pool != &limen::memory_pool::global ) {
		subpoolSizes -= pool.capacity;
		limen::memory_pool::free( limen::memory_pool::global,  pool.memory, pool.capacity );
	} else {
		limen::allocator::free_m( pool.memory, pool.capacity );
	}

	// per-pool destruction
	switch ( pool.strategy ) {
		case limen::MemoryPool::Strategy::BUDDY: {
			limen::allocator::free_m(pool.state.buddy.splitBlockBitset);
			pool.state.buddy.splitBlockBitset = NULL;
			limen::allocator::free_m(pool.state.buddy.freeBlockBitset);
			pool.state.buddy.freeBlockBitset = NULL;
			break;
		}
	}
CLEAR:
	pool.capacity = 0;
	pool.used = 0;
	pool.memory = NULL;
}

LIMEN_POOL_NO_ASAN pod::Allocation limen::memory_pool::allocate( limen::MemoryPool& pool, size_t size, size_t alignment ) {
	pod::Allocation alloc;
#if LIMEN_MEMORYPOOL_MUTEX
	std::lock_guard<std::mutex> lock(pool.mutex);
#endif

	if ( pool.memory == nullptr || pool.capacity == 0 ) goto MANUAL_MALLOC; // dead pool (e.g. statically destructed already): malloc instead of walking stale buddy state

	switch ( pool.strategy ) {
		case limen::MemoryPool::Strategy::LINEAR: {
			// get next free space
			uintptr_t currentPtr = (uintptr_t) pool.memory + pool.state.linear.offset;

			// realign
			size_t padding = 0;
			if ( alignment > 0 ) {
				uintptr_t a = limen::alignment((void*) currentPtr, alignment);
				padding = a == 0 ? 0 : alignment - a;
			}

			// oom
			if ( pool.state.linear.offset + padding + size > pool.capacity ) {
				goto MANUAL_MALLOC;
			}

			// allocate
			alloc.pointer = currentPtr + padding;
			alloc.size = size;

			// move offset forward
			pool.state.linear.offset += padding + size;
			goto RETURN;
		}
		case limen::MemoryPool::Strategy::POOL: {
			// oom
			if ( size > pool.state.pool.fixedChunkSize || pool.state.pool.freeListHead == nullptr ) {
				goto MANUAL_MALLOC;
			}

			// allocate
			alloc.pointer = (uintptr_t) pool.state.pool.freeListHead;
			alloc.size = pool.state.pool.fixedChunkSize;

			// move head to next free spot
			pool.state.pool.freeListHead = *reinterpret_cast<void**>(pool.state.pool.freeListHead); // ???
			goto RETURN;
		}
		case limen::MemoryPool::Strategy::SEGREGATED: {
			// find bucket level
			size_t bucketIdx = getBucketIndex(size, pool.state.segregated.minChunkSize);
			size_t bucketSize = pool.state.segregated.minChunkSize << bucketIdx;

			// search within the free list first
			if ( pool.state.segregated.freeListHeads[bucketIdx] != nullptr ) {
				alloc.pointer = (uintptr_t)pool.state.segregated.freeListHeads[bucketIdx];
				alloc.size = bucketSize;
				pool.state.segregated.freeListHeads[bucketIdx] = *reinterpret_cast<void**>(alloc.pointer);
				goto RETURN;
			}

			// oom
			if (pool.state.segregated.offset + bucketSize > pool.capacity) {
				goto MANUAL_MALLOC;
			}

			// allocate
			alloc.pointer = (uintptr_t) pool.memory + pool.state.segregated.offset;
			alloc.size = bucketSize;
			
			// move offset to next free spot
			pool.state.segregated.offset += bucketSize;
			goto RETURN;
		}
		case limen::MemoryPool::Strategy::BUDDY: {
			// realign
			size_t requestedSize = size;
			if ( alignment > 0 && size < alignment ) requestedSize = alignment;

			// find target level
			size_t currentSize = pool.state.buddy.minBlockSize;
			size_t targetLevel = getTargetLevel(requestedSize, currentSize, pool.state.buddy.maxLevel);

			// find a free block at target level or higher
			size_t allocLevel = targetLevel;
			while ( allocLevel <= pool.state.buddy.maxLevel && pool.state.buddy.freeLists[allocLevel] == nullptr ) {
				allocLevel++;
			}

			// oom
			if ( allocLevel > pool.state.buddy.maxLevel ) {
				goto MANUAL_MALLOC;
			}

			// pop the block from the higher level
			void* block = pool.state.buddy.freeLists[allocLevel];
#if LIMEN_POOL_TRACK
			trackCheckFreeBlock( pool, block, allocLevel );
#endif
			buddyRemove( pool, block, allocLevel ); // it is the head of its list

			// split downwards to the target level
			while (allocLevel > targetLevel) {
				// mark the current block as split before dropping down
				size_t offset = (uintptr_t) block - (uintptr_t) pool.memory;
				size_t nodeIndex = getTreeNodeIndex( offset, allocLevel, pool.state.buddy.maxLevel, pool.state.buddy.minBlockSize );
				setBit(pool.state.buddy.splitBlockBitset, nodeIndex);

				allocLevel--;
				size_t halfSize = pool.state.buddy.minBlockSize << allocLevel;

				void* buddy = (void*) ((uintptr_t) block + halfSize); // right half

				// push buddy to the free list of this lower level
				buddyPush( pool, buddy, allocLevel );
			}

			// allocate
			alloc.pointer = (uintptr_t) block;
			alloc.size = currentSize;
			goto RETURN;
		}
		default: {
			LIMEN_EXCEPTION("invalid strategy: {}", pool.strategy);
			break;
		}
	}
MANUAL_MALLOC:
#if LIMEN_MEMORYPOOL_INVALID_MALLOC
	alloc.size = 0; // orphaned
	alloc.pointer = (uintptr_t) limen::allocator::malloc_m(size);
	//LIMEN_MSG_DEBUG("allocating orphan: {} bytes at {}", size, (void*) alloc.pointer);

#if LIMEN_MEMORYPOOL_STORE_ORPHANS
	pool.orphaned.emplace_back( alloc );
#endif
#else
	LIMEN_EXCEPTION("cannot malloc: {}", size );
#endif

RETURN:
	pool.used += alloc.size;
	if ( alloc.size ) LIMEN_POOL_UNPOISON( alloc.pointer, alloc.size ); // orphans (size 0) came from malloc
#if LIMEN_POOL_TRACK
	if ( alloc.size ) trackAllocate( pool, alloc.pointer, size, alloc.size );
#endif
	LIMEN_ASSERT(alloc.pointer);
	return alloc;
}

LIMEN_POOL_NO_ASAN bool limen::memory_pool::free( limen::MemoryPool& pool, void* pointer, size_t size ) {
	if ( !pointer ) return false;
	if ( pool.memory == nullptr || pool.capacity == 0 ) return false; // dead pool: dropping the free (leak) beats std::free()-ing a pointer into a freed arena
#if LIMEN_MEMORYPOOL_MUTEX
	std::lock_guard<std::mutex> lock(pool.mutex);
#endif
	bool oob = !exists( pool, pointer, size );
	if ( oob ) goto MANUAL_FREE;

	switch ( pool.strategy ) {
		case limen::MemoryPool::Strategy::LINEAR: {
			LIMEN_EXCEPTION("cannot free individual allocation");
			return false;
		}

		case limen::MemoryPool::Strategy::POOL: {
			void** chunk = reinterpret_cast<void**>(pointer);
			*chunk = pool.state.pool.freeListHead; // point freed chunk to current head
			pool.state.pool.freeListHead = pointer; // freed chunk is now the new head
			goto RETURN;
		}
		case limen::MemoryPool::Strategy::SEGREGATED: {
			LIMEN_ASSERT(size > 0);
			size_t bucketIdx = getBucketIndex(size, pool.state.segregated.minChunkSize);

			void** chunk = reinterpret_cast<void**>(pointer);
			*chunk = pool.state.segregated.freeListHeads[bucketIdx]; // point freed chunk to current head
			pool.state.segregated.freeListHeads[bucketIdx] = pointer; // freed chunk is now the new head
			goto RETURN;
		}
		case limen::MemoryPool::Strategy::BUDDY: {
			LIMEN_ASSERT( size > 0 );
			void* block = pointer;

			// attempt to merge with buddies
			size_t currentSize = pool.state.buddy.minBlockSize;
			size_t level = getTargetLevel(size, currentSize, pool.state.buddy.maxLevel);
			while ( level < pool.state.buddy.maxLevel ) {
				void* buddy = getBuddy(block, currentSize, pool.memory);

				bool buddyIsFree = getBit( pool.state.buddy.freeBlockBitset, buddyNode( pool, buddy, level ) );
				if ( buddyIsFree ) buddyRemove( pool, buddy, level );

				// buddy is allocated or split, stop merging
				if ( !buddyIsFree ) break;

				// merge; new block pointer is the minimum of the two
				block = (block < buddy) ? block : buddy;
				currentSize <<= 1;
				level++;
			}

			// push final block onto the appropriate free list
			buddyPush( pool, block, level );
			goto RETURN;
		}
		default: {
			LIMEN_EXCEPTION("invalid strategy: {}", pool.strategy);
			break;
		}
	}
MANUAL_FREE:
#if LIMEN_MEMORYPOOL_STORE_ORPHANS
	if ( oob ) {
		auto it = pool.orphaned.begin();
		for ( ; it != pool.orphaned.end(); ++it ) {
			if ( (uintptr_t) pointer == it->pointer && ((size > 0 && it->size == size) || (size == 0)) ) break;
		}

		if ( it != pool.orphaned.end() ) {
			//LIMEN_MSG_DEBUG("manually freeing orphan {}", pointer);
			limen::allocator::free_m( pointer );
			pool.orphaned.erase(it);
			return true;
		}
	}
#endif

#if LIMEN_MEMORYPOOL_INVALID_FREE
	//LIMEN_MSG_DEBUG("memory pool {}: manually freeing {}", (void*) &pool, pointer );
	limen::allocator::free_m(pointer);
	return true;
#else
	LIMEN_ASSERT("cannot free: {}", pointer);
	return false;
#endif

RETURN:
	pool.used -= size;
#if LIMEN_POOL_TRACK
	trackFree( pool, (uintptr_t) pointer, size );
#endif
	LIMEN_POOL_POISON( pointer, size );
	return true;
}
size_t limen::memory_pool::size( const limen::MemoryPool& pool ) {
	return pool.capacity;
}
void* limen::memory_pool::alloc( limen::MemoryPool& pool, size_t size, size_t alignment ) {
	auto allocation = limen::memory_pool::allocate( pool, size, alignment );
	return (void*) allocation.pointer;
}
LIMEN_POOL_NO_ASAN bool limen::memory_pool::exists( limen::MemoryPool& pool, void* pointer, size_t size ) {
	// if pointer lies before the start of the pool, or if it lies after the end of the pool
	return pool.memory <= pointer && pointer < (void*) ((uintptr_t) pool.memory + pool.capacity);
}

size_t limen::memory_pool::allocated( const limen::MemoryPool& pool ) {
	return pool.used;
}
limen::stl::string limen::memory_pool::stats( const limen::MemoryPool& pool, bool readable ) {
	ext::json::Value metadata;
	auto size = pool.capacity;
	auto used = pool.used;
	auto free = pool.capacity - pool.used;
	if ( readable ) {
		limen::stl::string strategy;
		switch ( pool.strategy ) {
			case limen::MemoryPool::Strategy::LINEAR: {
				strategy = "linear";
			} break;
			case limen::MemoryPool::Strategy::POOL: {
				strategy = "pool";
			} break;
			case limen::MemoryPool::Strategy::SEGREGATED: {
				strategy = "segregated";
			} break;
			case limen::MemoryPool::Strategy::BUDDY: {
				strategy = "buddy";
			} break;
			default: {
				strategy = "?";
			} break;
		}
		// if global pool, offset by subpool sizes
		if ( &pool == &limen::memory_pool::global ) {
			size -= subpoolSizes;
			used -= subpoolSizes;
			free -= subpoolSizes;
		}

		metadata["size"] = limen::string::si( size, "B" );
		metadata["used"] = limen::string::si( used, "B" );
		metadata["free"] = limen::string::si( free, "B" );
		metadata["strategy"] = strategy;
	} else {
		metadata["size"] = size;
		metadata["used"] = used;
		metadata["free"] = free;
		metadata["strategy"] = (int) pool.strategy;
	}
	return ext::json::encode( metadata );
}
/*
pod::Allocation& limen::memory_pool::fetch( limen::MemoryPool& pool, void* pointer, size_t size ) {
	LIMEN_EXCEPTION("unimplemented");
}
const limen::MemoryPool::allocations_t& limen::memory_pool::allocations( const limen::MemoryPool& pool ) {
	LIMEN_EXCEPTION("unimplemented")
}
*/
//
limen::MemoryPool::MemoryPool( size_t size ) {
	if ( size > 0 ) limen::memory_pool::initialize( *this, size );
}
limen::MemoryPool::~MemoryPool( ) {
	if ( this == &limen::memory_pool::global ) return; // intentional leak: engine-wide statics (vfs::mounts, log history, ...) allocate from global and may statically destruct *after* us — static destruction order across TUs is undefined, and unmapping the arena under them is a teardown-time SIGSEGV. The OS reclaims it anyway.
	limen::memory_pool::destroy( *this );
}

#if LIMEN_MEMORYPOOL_TEST
	#include "tests.inl"
#endif