/*
template<typename T>
typename limen::Allocator<T>::value_type* limen::Allocator<T>::allocate( size_t n ) {
	return static_cast<typename limen::Allocator<T>::value_type*>( limen::allocator::allocate( n * sizeof(T) ) );
}
template<typename T>
void limen::Allocator<T>::deallocate( typename limen::Allocator<T>::value_type* p, size_t size ) noexcept {
	return limen::allocator::deallocate( (void*) p, size );
}

template<typename T>
typename limen::Mallocator<T>::value_type* limen::Mallocator<T>::allocate( size_t n ) {
	return static_cast<typename limen::Mallocator<T>::value_type*>( limen::allocator::malloc_m( n * sizeof(T) ) );
}
template<typename T>
void limen::Mallocator<T>::deallocate( typename limen::Mallocator<T>::value_type* p, size_t size ) noexcept {
	limen::allocator::free_m( p );
}
*/