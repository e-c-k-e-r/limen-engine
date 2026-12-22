#include <cstdlib> // malloc, free
#include <utility>

// a default T, constructed in place; the allocation is zeroed first, so a type with no copy constructor still works
template<typename T>
pod::Userdata limen::userdata::create() {
	return limen::userdata::create<T>( limen::userdata::memoryPool );
}
template<typename T>
pod::Userdata limen::userdata::create( const T& data ) {
	return limen::userdata::create<T>( limen::userdata::memoryPool, data );
}
template<typename T>
pod::Userdata limen::userdata::create( T&& data ) {
	return limen::userdata::create<T>( limen::userdata::memoryPool, std::move( data ) );
}
template<typename T>
pod::Userdata limen::userdata::create( limen::MemoryPool& requestedMemoryPool ) {
	static_assert( std::is_default_constructible_v<T>, "userdata: the type has no default constructor" );
	limen::userdata::registerTrait<T>();
	pod::Userdata userdata = limen::userdata::create( requestedMemoryPool, sizeof(T), NULL, LIMEN_USERDATA_CTTI(T) );
	::new ( userdata.data ) T();
	return userdata;
}
template<typename T>
pod::Userdata limen::userdata::create( limen::MemoryPool& requestedMemoryPool, const T& data ) {
	static_assert( std::is_copy_constructible_v<T>, "userdata: the type cannot be copied" );
	limen::userdata::registerTrait<T>();
	pod::Userdata userdata = limen::userdata::create( requestedMemoryPool, sizeof(T), NULL, LIMEN_USERDATA_CTTI(T) );
	::new ( userdata.data ) T( data );
	return userdata;
}
template<typename T>
pod::Userdata limen::userdata::create( limen::MemoryPool& requestedMemoryPool, T&& data ) {
	static_assert( std::is_move_constructible_v<T>, "userdata: the type cannot be moved" );
	limen::userdata::registerTrait<T>();
	pod::Userdata userdata = limen::userdata::create( requestedMemoryPool, sizeof(T), NULL, LIMEN_USERDATA_CTTI(T) );
	::new ( userdata.data ) T( std::move( data ) );
	return userdata;
}
// Easy way to get the userdata as a reference
template<typename T>
T& limen::userdata::get( pod::Userdata& userdata, bool validate ) {
	if ( validate && !limen::userdata::is<T>( userdata ) ) {
		LIMEN_EXCEPTION("Userdata size|type mismatch");
	}
	union {
		void* original;
		T* casted;
	} cast;
	cast.original = userdata.data;
	return *cast.casted;
}
template<typename T>
const T& limen::userdata::get( const pod::Userdata& userdata, bool validate ) {
	if ( validate && !limen::userdata::is<T>( userdata ) ) {
		LIMEN_EXCEPTION("Userdata size|type mismatch");
	}
	union {
		const void* original;
		const T* casted;
	} cast;
	cast.original = userdata.data;
	return *cast.casted;
}

template<typename T>
bool limen::userdata::is( const pod::Userdata& userdata ) {
	if ( userdata.type != LIMEN_USERDATA_CTTI(void) ) return userdata.type == LIMEN_USERDATA_CTTI(T) && userdata.len == sizeof(T);
	return userdata.len == sizeof(T);
}

template<typename T> void limen::userdata::construct( void* dst, const void* src ) {
	::new (dst) T(*static_cast<const T*>(src));
}
template<typename T> void limen::userdata::destruct( void* p ) {
	static_cast<T*>(p)->~T();
}
template<typename T> const pod::UserdataTraits& limen::userdata::registerTrait() {
	static const pod::UserdataTraits& trait = []() -> const pod::UserdataTraits& {
		void (*constructor)(void*, const void*) = NULL;
		if constexpr ( std::is_copy_constructible_v<T> ) constructor = &limen::userdata::construct<T>;
		return limen::userdata::addTrait( LIMEN_USERDATA_CTTI(T), TYPE_NAME(T), constructor, &limen::userdata::destruct<T> );
	}();
	return trait;
}

// No need to cast data to a pointer AND get the data's size!
template<typename T>
pod::Userdata& limen::Userdata::create() {
	this->destroy();
	return this->m_pod = limen::userdata::create<T>();
}
template<typename T>
pod::Userdata& limen::Userdata::create( const T& data ) {
	this->destroy();
	return this->m_pod = limen::userdata::create<T>( data );
}
template<typename T>
pod::Userdata& limen::Userdata::create( T&& data ) {
	this->destroy();
	return this->m_pod = limen::userdata::create<T>( std::move( data ) );
}
// Easy way to get the userdata as a reference
template<typename T>
T& limen::Userdata::get( bool validate ) {
	return limen::userdata::get<T>( this->m_pod, validate );
}
// Easy way to get the userdata as a const-reference
template<typename T>
const T& limen::Userdata::get( bool validate ) const {
	return limen::userdata::get<T>( this->m_pod, validate );
}

template<typename T>
bool limen::Userdata::is() const {
	return limen::userdata::is<T>( this->m_pod );
}

// I am not proud of having to do this
template<typename T>
void limen::Userdata::alias( T& data ) {
	this->destroy();
	this->aliased = true;
	this->m_pod.len = sizeof(T);
	this->m_pod.data = (void*) &data;
	this->m_pod.type = LIMEN_USERDATA_CTTI(T);
}
