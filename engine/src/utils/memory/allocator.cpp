#include <uf/utils/memory/allocator.h>
#include <uf/utils/memory/pool.h>
#include <uf/utils/debug/profile.h>

namespace impl {
	using alloc_func_t = void* (*)(size_t);
	using free_func_t  = void  (*)(void*, size_t);

	void* pool_alloc( size_t n ) {
		return uf::memory_pool::global.alloc( n );
	}
	void pool_free( void* p, size_t n ) {
		uf::memory_pool::global.free( p, n );
	}

#if UF_MEMORYPOOL_OVERRIDE_DEFAULT
	alloc_func_t alloc_fn = impl::pool_alloc;
	free_func_t free_fn = impl::pool_free;
#else
	alloc_func_t alloc_fn = uf::allocator::malloc_m;
	free_func_t free_fn = uf::allocator::free_m;
#endif
}

void uf::allocator::override( bool state ) {
	if ( uf::memory_pool::global.size() == 0 ) state = false;
	if ( state ) {
		impl::alloc_fn = impl::pool_alloc;
		impl::free_fn = impl::pool_free;
	} else {
		impl::alloc_fn = uf::allocator::malloc_m;
		impl::free_fn = uf::allocator::free_m;
	}
}

void* uf::allocator::allocate( size_t n ) {
	if ( uf::profile::enabled ) uf::profile::allocation( n );
	return impl::alloc_fn( n );
}

void uf::allocator::deallocate( void* p, size_t n ) {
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
void* uf::allocator::allocate( size_t n, size_t alignment ) { return ::aligned( uf::allocator::allocate( ::padded( n, alignment ) ), alignment ); }
void uf::allocator::deallocate( void* p, size_t n, size_t alignment ) { if ( p ) uf::allocator::deallocate( ::takenOf( p ), ::padded( n, alignment ) ); }
void* uf::allocator::malloc_m( size_t n, size_t alignment ) { return ::aligned( uf::allocator::malloc_m( ::padded( n, alignment ) ), alignment ); }
void uf::allocator::free_m( void* p, size_t n, size_t alignment ) { if ( p ) uf::allocator::free_m( ::takenOf( p ), ::padded( n, alignment ) ); }

void* uf::allocator::malloc_m( size_t n ) {
	void* p = std::malloc( n );
	if ( !p ) UF_EXCEPTION("bad alloc");
	return p;
}

void uf::allocator::free_m( void* p, size_t n ) {
	std::free( p );
}

#if UF_MEMORYPOOL_OVERRIDE_NEW_DELETE
void* operator new( size_t n ) {
	void* p = uf::allocator::malloc_m( n );
	return p;
}

void operator delete( void* p ) noexcept {
	uf::allocator::free_m( p, 0 );
}

void* operator new[]( size_t n ) {
	void* p = uf::allocator::malloc_m( n );
	return p;
}

void operator delete[]( void* p ) noexcept {
	uf::allocator::free_m( p, 0 );
}

void operator delete( void* p, size_t n ) noexcept {
	uf::allocator::free_m( p, n );
}

void operator delete[]( void* p, size_t n ) noexcept {
	uf::allocator::free_m( p, n );
}
#endif