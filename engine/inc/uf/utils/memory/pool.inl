template<typename T>
T& uf::memory_pool::alloc( uf::MemoryPool& pool, const T& data/*, size_t alignment*/ ) {
	auto allocation = uf::memory_pool::allocate( pool, sizeof(data), uf::memory_pool::alignment == 0 ? alignof(T) : uf::memory_pool::alignment );
	union {
		void* from;
		T* to;
	} kludge;
	kludge.from = (void*) allocation.pointer;
	::new (kludge.to) T(data);
	return *kludge.to;
}
template<typename T>
pod::Allocation uf::memory_pool::allocate( uf::MemoryPool& pool, const T& data/*, size_t alignment*/ ) {
	auto allocation = uf::memory_pool::allocate( pool, sizeof(data), uf::memory_pool::alignment == 0 ? alignof(T) : uf::memory_pool::alignment );
	if ( !allocation.pointer ) return allocation;
	union {
		void* from;
		T* to;
	} kludge;
	kludge.from = (void*) allocation.pointer;
	::new (kludge.to) T(data);
	return allocation;
}
template<typename T>
bool uf::memory_pool::exists( uf::MemoryPool& pool, const T& data ) {
	return std::is_pointer<T>::value ? uf::memory_pool::exists( pool, (void*) data ) : uf::memory_pool::exists( pool, (void*) &data, sizeof(data) );
}
template<typename T>
bool uf::memory_pool::free( uf::MemoryPool& pool, const T& data ) {
#if __cplusplus >= 201703L
	if constexpr (std::is_pointer_v<T>) {
		return uf::memory_pool::free( pool, (void*) data, sizeof(std::remove_pointer_t<T>) );
	} else {
		return uf::memory_pool::free( pool, (void*) &data, sizeof(T) );
	}
#else
	return std::is_pointer<T>::value
		? uf::memory_pool::free( pool, (void*) data, sizeof(typename std::remove_pointer<T>::type) )
		: uf::memory_pool::free( pool, (void*) &data, sizeof(T) );
#endif
}

size_t uf::MemoryPool::size() const { return uf::memory_pool::size( *this ); }
size_t uf::MemoryPool::allocated() const { return uf::memory_pool::allocated( *this ); }
uf::stl::string uf::MemoryPool::stats( bool readable ) const { return uf::memory_pool::stats( *this, readable ); }
void uf::MemoryPool::initialize( size_t size, uf::MemoryPool::Strategy strategy, size_t chunkSize ) { return uf::memory_pool::initialize( *this, size, strategy, chunkSize ); }
void uf::MemoryPool::destroy() { return uf::memory_pool::destroy( *this ); }

//pod::Allocation uf::MemoryPool::allocate( void* data, size_t size/*, size_t alignment*/ ) { return uf::memory_pool::allocate( *this, data, size/*, alignment*/ ); }
//void* uf::MemoryPool::alloc( void* data, size_t size/*, size_t alignment*/ ) { return uf::memory_pool::alloc( *this, data, size/*, alignment*/ ); }
//void* uf::MemoryPool::alloc( size_t size, void* data/*, size_t alignment*/ ) { return uf::memory_pool::alloc( *this, data, size/*, alignment*/ ); }
pod::Allocation uf::MemoryPool::allocate( size_t size/*, size_t alignment*/ ) { return uf::memory_pool::allocate( *this, size/*, alignment*/ ); }
void* uf::MemoryPool::alloc( size_t size/*, size_t alignment*/ ) { return uf::memory_pool::alloc( *this, size/*, alignment*/ ); }
//pod::Allocation& uf::MemoryPool::fetch( void* data, size_t size ) { return uf::memory_pool::fetch( *this, data, size ); }
bool uf::MemoryPool::exists( void* data, size_t size ) { return uf::memory_pool::exists( *this, data, size ); }
bool uf::MemoryPool::free( void* data, size_t size ) { return uf::memory_pool::free( *this, data, size ); }

//const uf::MemoryPool::allocations_t& uf::MemoryPool::allocations() const { return uf::memory_pool::allocations( *this ); }

template<typename T> T& uf::MemoryPool::alloc( const T& data/*, size_t alignment*/ ) { return uf::memory_pool::alloc( *this, data/*, alignment*/ ); }
template<typename T> pod::Allocation uf::MemoryPool::allocate( const T& data/*, size_t alignment*/ ) { return uf::memory_pool::allocate( *this, data/*, alignment*/ ); }
template<typename T> bool uf::MemoryPool::exists( const T& data ) { return uf::memory_pool::exists( *this, data ); }
template<typename T> bool uf::MemoryPool::free( const T& data ) { return uf::memory_pool::free( *this, data ); }