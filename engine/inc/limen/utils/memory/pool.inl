template<typename T>
T& limen::memory_pool::alloc( limen::MemoryPool& pool, const T& data/*, size_t alignment*/ ) {
	auto allocation = limen::memory_pool::allocate( pool, sizeof(data), limen::memory_pool::alignment == 0 ? alignof(T) : limen::memory_pool::alignment );
	union {
		void* from;
		T* to;
	} kludge;
	kludge.from = (void*) allocation.pointer;
	::new (kludge.to) T(data);
	return *kludge.to;
}
template<typename T>
pod::Allocation limen::memory_pool::allocate( limen::MemoryPool& pool, const T& data/*, size_t alignment*/ ) {
	auto allocation = limen::memory_pool::allocate( pool, sizeof(data), limen::memory_pool::alignment == 0 ? alignof(T) : limen::memory_pool::alignment );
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
bool limen::memory_pool::exists( limen::MemoryPool& pool, const T& data ) {
	return std::is_pointer<T>::value ? limen::memory_pool::exists( pool, (void*) data ) : limen::memory_pool::exists( pool, (void*) &data, sizeof(data) );
}
template<typename T>
bool limen::memory_pool::free( limen::MemoryPool& pool, const T& data ) {
#if __cplusplus >= 201703L
	if constexpr (std::is_pointer_v<T>) {
		return limen::memory_pool::free( pool, (void*) data, sizeof(std::remove_pointer_t<T>) );
	} else {
		return limen::memory_pool::free( pool, (void*) &data, sizeof(T) );
	}
#else
	return std::is_pointer<T>::value
		? limen::memory_pool::free( pool, (void*) data, sizeof(typename std::remove_pointer<T>::type) )
		: limen::memory_pool::free( pool, (void*) &data, sizeof(T) );
#endif
}
