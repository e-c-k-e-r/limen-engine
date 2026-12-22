#if LIMEN_USE_PVR

#include <limen/ext/pvr/vram.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/vector.h>
#include <cstring>

#if LIMEN_ENV_DREAMCAST
#include <dc/pvr.h>
#include <dc/sq.h>
// KallistiOS's, after pvr_init: an offset is the place's address within video memory, as a header has it
namespace {
	struct Taken { pvr_ptr_t pointer; uint32_t size; };
	limen::stl::map<uint32_t, Taken> taken;
	size_t inUse = 0;
}
void ext::pvr::vram::initialize() {}
void ext::pvr::vram::destroy() {
	for ( auto& [ offset, t ] : ::taken ) pvr_mem_free( t.pointer );
	::taken.clear(); ::inUse = 0;
}
uint32_t ext::pvr::vram::allocate( size_t bytes ) {
	if ( bytes == 0 ) bytes = 32;
	const uint32_t size = (uint32_t) ( ( bytes + 31 ) & ~(size_t) 31 );
	pvr_ptr_t pointer = pvr_mem_malloc( size );
	if ( !pointer ) return NONE;
	const uint32_t offset = (uint32_t) (uintptr_t) pointer & ( PVR_RAM_SIZE - 1 );
	::taken[offset] = { pointer, size };
	::inUse += size;
	return offset;
}
void ext::pvr::vram::release( uint32_t offset ) {
	auto it = ::taken.find( offset );
	if ( it == ::taken.end() ) return;
	pvr_mem_free( it->second.pointer );
	::inUse -= it->second.size;
	::taken.erase( it );
}
// whole 32-byte blocks through the store queues, the rest through a block of its own (video memory takes no byte writes)
void ext::pvr::vram::write( uint32_t offset, const void* data, size_t bytes ) {
	auto it = ::taken.find( offset );
	if ( it == ::taken.end() || bytes > it->second.size ) return;
	uint8_t* to = (uint8_t*) it->second.pointer;
	const size_t whole = bytes & ~(size_t) 31;
	if ( whole ) pvr_txr_load( data, to, whole );
	if ( bytes > whole ) {
		alignas(32) uint8_t last[32] = {};
		memcpy( last, (const uint8_t*) data + whole, bytes - whole );
		pvr_txr_load( last, to + whole, 32 );
	}
}
const uint8_t* ext::pvr::vram::memory() { return NULL; }
size_t ext::pvr::vram::available() { return pvr_mem_available(); }
size_t ext::pvr::vram::used() { return ::inUse; }
#else
// the PC's: first fit over 8 MB, neighbours merged when let go
namespace {
	limen::stl::vector<uint8_t> arena;
	limen::stl::map<uint32_t, uint32_t> holes; // offset: size
	limen::stl::map<uint32_t, uint32_t> taken;
}

void ext::pvr::vram::initialize() {
	::arena.assign( SIZE, 0 );
	::holes.clear(); ::taken.clear();
	::holes[0] = (uint32_t) SIZE;
}
void ext::pvr::vram::destroy() {
	::arena.clear(); ::arena.shrink_to_fit();
	::holes.clear(); ::taken.clear();
}
uint32_t ext::pvr::vram::allocate( size_t bytes ) {
	if ( bytes == 0 ) bytes = 32;
	const uint32_t size = (uint32_t) ( ( bytes + 31 ) & ~(size_t) 31 );
	for ( auto it = ::holes.begin(); it != ::holes.end(); ++it ) {
		if ( it->second < size ) continue;
		const uint32_t offset = it->first, left = it->second - size;
		::holes.erase( it );
		if ( left ) ::holes[offset + size] = left;
		::taken[offset] = size;
		return offset;
	}
	return NONE;
}
void ext::pvr::vram::release( uint32_t offset ) {
	auto it = ::taken.find( offset );
	if ( it == ::taken.end() ) return;
	uint32_t start = offset, size = it->second;
	::taken.erase( it );
	auto next = ::holes.lower_bound( start );
	if ( next != ::holes.end() && next->first == start + size ) { size += next->second; next = ::holes.erase( next ); }
	if ( next != ::holes.begin() ) {
		auto previous = std::prev( next );
		if ( previous->first + previous->second == start ) { start = previous->first; size += previous->second; ::holes.erase( previous ); }
	}
	::holes[start] = size;
}
void ext::pvr::vram::write( uint32_t offset, const void* data, size_t bytes ) {
	if ( offset == NONE || (size_t) offset + bytes > ::arena.size() ) return;
	memcpy( ::arena.data() + offset, data, bytes );
}
const uint8_t* ext::pvr::vram::memory() { return ::arena.empty() ? NULL : ::arena.data(); }
size_t ext::pvr::vram::available() {
	size_t total = 0;
	for ( auto& [ offset, size ] : ::holes ) total += size;
	return total;
}
size_t ext::pvr::vram::used() {
	size_t total = 0;
	for ( auto& [ offset, size ] : ::taken ) total += size;
	return total;
}
#endif

#endif
