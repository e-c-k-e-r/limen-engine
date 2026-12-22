inline bool limen::aligned(const void* ptr, uintptr_t alignment) noexcept {
	return !( ((uintptr_t) ptr) % alignment );
}
template<class T> inline bool limen::aligned(const void* ptr) noexcept {
	return limen::aligned( ptr, alignof(T) );
}

inline uintptr_t limen::alignment(const void* ptr, uintptr_t a) noexcept {
	return ((uintptr_t) ptr) % a;
}
template<class T> inline uintptr_t limen::alignment(const void* ptr) noexcept {
	return limen::alignment( ptr, alignof(T) );
}

inline uint8_t* limen::realign(uint8_t* ptr, uintptr_t a) noexcept {
	const uintptr_t r = limen::alignment(ptr, a);
	if ( r != 0 ) ptr += a - r;
	return ptr;
}
template<class T> inline uint8_t* limen::realign(uint8_t* ptr) noexcept {
	return limen::realign( ptr, alignof(T) );
}