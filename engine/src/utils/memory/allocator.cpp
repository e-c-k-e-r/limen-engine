#include <limen/utils/memory/allocator.h>
#include <limen/utils/memory/pool.h>
#include <limen/utils/debug/profile.h>

namespace impl {
	using alloc_func_t = void* (*)(size_t);
	using free_func_t  = void  (*)(void*, size_t);

	void* pool_alloc( size_t n ) {
		return limen::memory_pool::alloc( limen::memory_pool::global,  n );
	}
	void pool_free( void* p, size_t n ) {
		limen::memory_pool::free( limen::memory_pool::global,  p, n );
	}

#if LIMEN_MEMORYPOOL_OVERRIDE_DEFAULT
	alloc_func_t alloc_fn = impl::pool_alloc;
	free_func_t free_fn = impl::pool_free;
#else
	alloc_func_t alloc_fn = limen::allocator::malloc_m;
	free_func_t free_fn = limen::allocator::free_m;
#endif
}

void limen::allocator::override( bool state ) {
	if ( limen::memory_pool::size( limen::memory_pool::global ) == 0 ) state = false;
	if ( state ) {
		impl::alloc_fn = impl::pool_alloc;
		impl::free_fn = impl::pool_free;
	} else {
		impl::alloc_fn = limen::allocator::malloc_m;
		impl::free_fn = limen::allocator::free_m;
	}
}

void* limen::allocator::allocate( size_t n ) {
	if ( limen::profile::enabled ) limen::profile::allocation( n );
	return impl::alloc_fn( n );
}

void limen::allocator::deallocate( void* p, size_t n ) {
	impl::free_fn( p, n );
}

namespace {
	// room for the alignment and the place taken, ahead of the aligned bytes
	size_t padded( size_t n, size_t alignment ) { return n + alignment - 1 + sizeof( void* ); }
	void* aligned( void* taken, size_t alignment ) {
		if ( !taken ) return NULL;
		const uintptr_t at = ( (uintptr_t) taken + sizeof( void* ) + alignment - 1 ) & ~(uintptr_t) ( alignment - 1 );
		( (void**) at )[-1] = taken;
		return (void*) at;
	}
	void* takenOf( void* p ) { return ( (void**) p )[-1]; }
}
void* limen::allocator::allocate( size_t n, size_t alignment ) { return ::aligned( limen::allocator::allocate( ::padded( n, alignment ) ), alignment ); }
void limen::allocator::deallocate( void* p, size_t n, size_t alignment ) { if ( p ) limen::allocator::deallocate( ::takenOf( p ), ::padded( n, alignment ) ); }
void* limen::allocator::malloc_m( size_t n, size_t alignment ) { return ::aligned( limen::allocator::malloc_m( ::padded( n, alignment ) ), alignment ); }
void limen::allocator::free_m( void* p, size_t n, size_t alignment ) { if ( p ) limen::allocator::free_m( ::takenOf( p ), ::padded( n, alignment ) ); }

void* limen::allocator::malloc_m( size_t n ) {
	void* p = std::malloc( n );
	if ( !p ) LIMEN_EXCEPTION("bad alloc");
	return p;
}

void limen::allocator::free_m( void* p, size_t n ) {
	std::free( p );
}

#if LIMEN_MEMORYPOOL_OVERRIDE_NEW_DELETE
void* operator new( size_t n ) {
	void* p = limen::allocator::malloc_m( n );
	return p;
}

void operator delete( void* p ) noexcept {
	limen::allocator::free_m( p, 0 );
}

void* operator new[]( size_t n ) {
	void* p = limen::allocator::malloc_m( n );
	return p;
}

void operator delete[]( void* p ) noexcept {
	limen::allocator::free_m( p, 0 );
}

void operator delete( void* p, size_t n ) noexcept {
	limen::allocator::free_m( p, n );
}

void operator delete[]( void* p, size_t n ) noexcept {
	limen::allocator::free_m( p, n );
}
#endif