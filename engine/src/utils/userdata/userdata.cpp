#include <limen/utils/userdata/userdata.h> 	// userdata
#include <limen/utils/io/fmt.h>
#include <cstdlib> 							// malloc, free
#include <cstring> 							// memcpy
#include <limen/utils/memory/memcpy.h>
#include <mutex>

limen::MemoryPool limen::userdata::memoryPool;
bool limen::userdata::autoValidate = true;

limen::stl::unordered_map<LIMEN_USERDATA_CTTI_TYPE, pod::UserdataTraits> limen::userdata::traits;
namespace {
	std::mutex traitsMutex;
	const pod::UserdataTraits none;
}

// Constructs a pod::Userdata struct
pod::Userdata limen::userdata::create( size_t len, const void* data, LIMEN_USERDATA_CTTI_TYPE type ) {
	return limen::userdata::create( limen::userdata::memoryPool, len, data, type );
}
void limen::userdata::destroy( pod::Userdata& userdata ) {
	return limen::userdata::destroy( limen::userdata::memoryPool, userdata );
}
pod::Userdata limen::userdata::copy( const pod::Userdata& userdata ) {
	return limen::userdata::copy( limen::userdata::memoryPool, userdata );
}

size_t limen::userdata::size( size_t len, size_t padding ) {
	return len;
}

//
pod::Userdata limen::userdata::create( limen::MemoryPool& requestedMemoryPool, size_t len, const void* data, LIMEN_USERDATA_CTTI_TYPE type ) {
	if ( len <= 0 ) return {};
	size_t requestedLen = size( len );
#if LIMEN_MEMORYPOOL_INVALID_MALLOC
	limen::MemoryPool& memoryPool = limen::memory_pool::size( requestedMemoryPool ) > 0 ? requestedMemoryPool : limen::memory_pool::global;
	pod::Userdata userdata = {
		.len = requestedLen,
		.type = type,
		.data = limen::memory_pool::alloc( memoryPool,  requestedLen ),
	};
#else
	limen::MemoryPool* memoryPool = NULL;
	if ( limen::memory_pool::size( requestedMemoryPool ) > 0 ) memoryPool = &requestedMemoryPool;
	else if ( limen::memory_pool::size( limen::memory_pool::global ) > 0 ) memoryPool = &limen::memory_pool::global;
	pod::Userdata userdata = {};
	if ( memoryPool ) userdata.data = memoryPool->alloc( requestedLen );
	else userdata.data = limen::allocator::malloc_m( requestedLen );
	userdata.len = requestedLen;
	userdata.type = type;
#endif
	auto& trait = limen::userdata::getTrait( userdata.type );
	if ( data && userdata.type != LIMEN_USERDATA_CTTI(void) ) {
		if ( !trait.constructor ) LIMEN_EXCEPTION( "userdata: {} is not copy-constructible", trait.name );
		trait.constructor( userdata.data, data );
	}
	else if ( data ) limen::stl::memcpy( userdata.data, data, requestedLen );
	else memset( userdata.data, 0, requestedLen );
	return userdata;
}
void limen::userdata::destroy( limen::MemoryPool& requestedMemoryPool, pod::Userdata& userdata ) {
	if ( !userdata.data ) return;
	auto& trait = limen::userdata::getTrait( userdata.type );
	if ( userdata.type != LIMEN_USERDATA_CTTI(void) && trait.destructor ) trait.destructor( userdata.data ); // (none: its module is closed)
#if LIMEN_MEMORYPOOL_INVALID_FREE
	limen::MemoryPool& memoryPool = limen::memory_pool::size( requestedMemoryPool ) > 0 ? requestedMemoryPool : limen::memory_pool::global;
	limen::memory_pool::free( memoryPool,  userdata.data, size(userdata.len) );
#else
	limen::MemoryPool* memoryPool = NULL;
	if ( limen::memory_pool::size( requestedMemoryPool ) > 0 ) memoryPool = &requestedMemoryPool;
	else if ( limen::memory_pool::size( limen::memory_pool::global ) > 0 ) memoryPool = &limen::memory_pool::global;

	if ( memoryPool ) memoryPool->free( userdata.data, size(userdata.len) );
	else limen::allocator::free_m(userdata.data);
#endif
	userdata.len = 0;
	userdata.data = NULL;
	userdata.type = LIMEN_USERDATA_CTTI(void);
}
pod::Userdata limen::userdata::copy( limen::MemoryPool& requestedMemoryPool, const pod::Userdata& userdata ) {
	if ( !userdata.data || userdata.len <= 0 ) return {};
	return limen::userdata::create( requestedMemoryPool, userdata.len, userdata.data, userdata.type );
}

const pod::UserdataTraits& limen::userdata::getTrait( LIMEN_USERDATA_CTTI_TYPE type ) {
	std::lock_guard<std::mutex> lock( ::traitsMutex );
	auto it = limen::userdata::traits.find( type );
	return it != limen::userdata::traits.end() ? it->second : ::none; // (an element's place outlives the map growing)
}
const pod::UserdataTraits& limen::userdata::addTrait( LIMEN_USERDATA_CTTI_TYPE type, const limen::stl::string& name, void (*constructor)(void*, const void*), void (*destructor)(void*) ) {
	std::lock_guard<std::mutex> lock( ::traitsMutex );
	auto& trait = limen::userdata::traits[type];
	if ( !trait.destructor ) {
		trait.name = name;
		trait.constructor = constructor;
		trait.destructor = destructor;
	}
	return trait;
}
size_t limen::userdata::forget( const std::function<bool( const void* )>& in ) {
	std::lock_guard<std::mutex> lock( ::traitsMutex );
	return std::erase_if( limen::userdata::traits, [&]( const auto& kv ) {
		return in( (const void*) kv.second.destructor ) || ( kv.second.constructor && in( (const void*) kv.second.constructor ) );
	} );
}

// 	C-tor

// 	Initializes POD
limen::Userdata::Userdata( size_t len, const void* data, LIMEN_USERDATA_CTTI_TYPE type ) {
	if ( len && data ) this->create( len, data, type );
}
// a copy of a POD's
limen::Userdata::Userdata( const pod::Userdata& userdata ) {
	this->create( userdata.len, userdata.data, userdata.type );
}
// Move c-tor
limen::Userdata::Userdata( Userdata&& move ) noexcept : aliased(move.aliased), m_pod(move.m_pod) {
	move.m_pod = {};
	move.aliased = false;
}
// Copy c-tor
limen::Userdata::Userdata( const Userdata& userdata ) {
	this->copy( userdata );
}

// 	Creates the POD
pod::Userdata& limen::Userdata::create( size_t len, const void* data, LIMEN_USERDATA_CTTI_TYPE type ) {
	if ( len <= 0 ) return this->m_pod;
	this->destroy();
	return this->m_pod = limen::userdata::create( len, data, type );
}
void limen::Userdata::move( Userdata& moved ) {
	if ( &moved == this ) return;
	this->destroy();
	this->m_pod = moved.m_pod;
	this->aliased = moved.aliased;
	moved.m_pod = {};
	moved.aliased = false;
}
void limen::Userdata::move( Userdata&& moved ) {
	this->move( moved );
}
void limen::Userdata::copy( const Userdata& userdata ) {
	if ( &userdata == this ) return;
	if ( !userdata.m_pod.data || !userdata.m_pod.len ) { this->destroy(); return; }
	this->create( userdata.m_pod.len, userdata.m_pod.data, userdata.m_pod.type );
}
// 	D-tor
limen::Userdata::~Userdata() noexcept {
	this->destroy();
}
// 	Destroys the POD
void limen::Userdata::destroy() {
	if ( !this->aliased ) limen::userdata::destroy( this->m_pod );
	this->m_pod = {};
	this->aliased = false;
}
// 	POD access
// 	Returns a reference of POD
limen::Userdata::pod_t& limen::Userdata::data() {
	return this->m_pod;
}
// 	Returns a const-reference of POD
const limen::Userdata::pod_t& limen::Userdata::data() const {
	return this->m_pod;
}
size_t limen::Userdata::size() const { return this->m_pod.len; }
LIMEN_USERDATA_CTTI_TYPE limen::Userdata::type() const { return this->m_pod.type; }
// 	Validity checks
bool limen::Userdata::initialized() const {
	return this->m_pod.len > 0 && this->m_pod.data;
}
// Overloaded ops
limen::Userdata::operator void*() {
	return this->m_pod.data;
}
limen::Userdata::operator void*() const {
	return this->m_pod.data;
}

limen::Userdata::operator bool() const {
	return this->initialized();
}

limen::Userdata& limen::Userdata::operator=( const pod::Userdata& userdata ) {
	this->create( userdata.len, userdata.data, userdata.type );
	return *this;
}
limen::Userdata& limen::Userdata::operator=( Userdata&& move ) {
	this->move( move );
	return *this;
}
limen::Userdata& limen::Userdata::operator=( const Userdata& copy ) {
	this->copy( copy );
	return *this;
}
