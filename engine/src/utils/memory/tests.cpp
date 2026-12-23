// buddy allocator, the engine's pools; freeing used to walk the whole free list
#include <limen/utils/memory/pool.h>
#include <limen/utils/tests/tests.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <random>
#include <vector>

namespace {
	struct Block { uintptr_t pointer; size_t size; uint8_t fill; };
}

TEST(MemoryPoolBuddy_FreedBlocksMergeBackIntoTheWholePool, {
	limen::MemoryPool pool;
	const size_t poolSize = 1 << 20;
	limen::memory_pool::initialize( pool, poolSize, limen::MemoryPool::Strategy::BUDDY, 64 );
	std::mt19937 random( 12345 );
	std::vector<Block> live;
	std::map<uintptr_t, size_t> ranges; // start -> end of what is handed out
	bool overlapped = false, corrupted = false;
	for ( int round = 0; round < 6000; ++round ) {
		if ( live.empty() || ( random() % 100 ) < 55 ) {
			size_t size = 1 + random() % 3000;
			auto allocation = limen::memory_pool::allocate( pool, size, 0 );
			if ( !allocation.size ) {
				limen::memory_pool::free( pool, (void*) allocation.pointer, size );
				continue;
			}
			auto next = ranges.lower_bound( allocation.pointer );
			if ( next != ranges.end() && next->first < allocation.pointer + allocation.size ) overlapped = true;
			if ( next != ranges.begin() && std::prev( next )->second > allocation.pointer ) overlapped = true;
			ranges[allocation.pointer] = allocation.pointer + allocation.size;
			uint8_t fill = (uint8_t) ( random() & 0xFF );
			std::memset( (void*) allocation.pointer, fill, size );
			live.push_back( { allocation.pointer, size, fill } );
		} else {
			size_t i = random() % live.size();
			auto& block = live[i];
			for ( size_t b = 0; b < block.size; ++b ) if ( ( (uint8_t*) block.pointer )[b] != block.fill ) { corrupted = true; break; }
			ranges.erase( block.pointer );
			limen::memory_pool::free( pool, (void*) block.pointer, block.size );
			live[i] = live.back();
			live.pop_back();
		}
	}
	EXPECT_FALSE( overlapped );
	EXPECT_FALSE( corrupted );
	std::shuffle( live.begin(), live.end(), random ); // the rest in another order than they came
	for ( auto& block : live ) limen::memory_pool::free( pool, (void*) block.pointer, block.size );
	auto whole = limen::memory_pool::allocate( pool, poolSize, 0 );
	EXPECT_TRUE( whole.size > 0 );
	EXPECT_EQ( whole.pointer, (uintptr_t) pool.memory );
	limen::memory_pool::free( pool, (void*) whole.pointer, poolSize );
	limen::memory_pool::destroy( pool );
})

#if !LIMEN_ENV_DREAMCAST // (a 64 MB pool and a time measured on a PC: not the Dreamcast's 16 MB)
// a free is O(1) however many blocks are free, 200 thousand in a second
TEST(MemoryPoolBuddy_FreeDoesNotSlowDownWithTheNumberOfFreeBlocks, {
	limen::MemoryPool pool;
	const size_t poolSize = 64 << 20;
	limen::memory_pool::initialize( pool, poolSize, limen::MemoryPool::Strategy::BUDDY, 64 );
	std::vector<uintptr_t> blocks;
	for ( int i = 0; i < 200000; ++i ) {
		auto allocation = limen::memory_pool::allocate( pool, 48, 0 );
		if ( allocation.size ) blocks.push_back( allocation.pointer );
	}
	EXPECT_TRUE( blocks.size() > 100000 );
	std::mt19937 random( 7 );
	std::shuffle( blocks.begin(), blocks.end(), random );
	auto start = std::chrono::steady_clock::now();
	for ( auto pointer : blocks ) limen::memory_pool::free( pool, (void*) pointer, 48 );
	double seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();
	EXPECT_TRUE( seconds < 2.0 );
	auto whole = limen::memory_pool::allocate( pool, poolSize, 0 );
	EXPECT_TRUE( whole.size > 0 );
	limen::memory_pool::free( pool, (void*) whole.pointer, poolSize );
	limen::memory_pool::destroy( pool );
})
#endif

#include <limen/utils/memory/vector.h>
// a type aligned past what malloc keeps sits on its boundary in the engine's containers (the pool's or malloc's)
TEST(Allocator_OveralignedTypesAreAligned, {
	struct alignas(64) Block { uint8_t bytes[64]; };
	limen::stl::vector<Block> blocks;
	int misplaced = 0;
	for ( int i = 0; i < 100; ++i ) {
		blocks.emplace_back();
		blocks.back().bytes[63] = (uint8_t) i;
		if ( (uintptr_t) blocks.data() % 64 ) ++misplaced;
	}
	EXPECT_EQ( misplaced, 0 );
	EXPECT_EQ( (int) blocks[99].bytes[63], 99 );
	limen::Mallocator<Block> mallocator;
	Block* some = mallocator.allocate( 3 );
	EXPECT_EQ( (uintptr_t) some % 64, (uintptr_t) 0 );
	mallocator.deallocate( some, 3 );
})
