#include <uf/utils/userdata/userdata.h> 	// userdata
#include <uf/utils/io/fmt.h>
#include <cstdlib> 							// malloc, free
#include <cstring> 							// memcpy
#include <uf/utils/memory/memcpy.h>
#include <mutex>

uf::MemoryPool uf::userdata::memoryPool;
bool uf::userdata::autoValidate = true;

uf::stl::unordered_map<UF_USERDATA_CTTI_TYPE, pod::UserdataTraits> uf::userdata::traits;
namespace {
	std::mutex traitsMutex;
	const pod::UserdataTraits none;
}

// Constructs a pod::Userdata struct
pod::Userdata uf::userdata::create( size_t len, const void* data, UF_USERDATA_CTTI_TYPE type ) {
	return uf::userdata::create( uf::userdata::memoryPool, len, data, type );
}
void uf::userdata::destroy( pod::Userdata& userdata ) {
	return uf::userdata::destroy( uf::userdata::memoryPool, userdata );
}
pod::Userdata uf::userdata::copy( const pod::Userdata& userdata ) {
	return uf::userdata::copy( uf::userdata::memoryPool, userdata );
}

size_t uf::userdata::size( size_t len, size_t padding ) {
	return len;
}

//
pod::Userdata uf::userdata::create( uf::MemoryPool& requestedMemoryPool, size_t len, const void* data, UF_USERDATA_CTTI_TYPE type ) {
	if ( len <= 0 ) return {};
	size_t requestedLen = size( len );
#if UF_MEMORYPOOL_INVALID_MALLOC
	uf::MemoryPool& memoryPool = requestedMemoryPool.size() > 0 ? requestedMemoryPool : uf::memory_pool::global;
	pod::Userdata userdata = {
		.len = requestedLen,
		.type = type,
		.data = memoryPool.alloc( requestedLen ),
	};
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( requestedMemoryPool.size() > 0 ) memoryPool = &requestedMemoryPool;
	else if ( uf::memory_pool::global.size() > 0 ) memoryPool = &uf::memory_pool::global;
	pod::Userdata userdata = {};
	if ( memoryPool ) userdata.data = memoryPool->alloc( requestedLen );
	else userdata.data = uf::allocator::malloc_m( requestedLen );
	userdata.len = requestedLen;
	userdata.type = type;
#endif
	auto& trait = uf::userdata::getTrait( userdata.type );
	if ( data && userdata.type != UF_USERDATA_CTTI(void) ) trait.constructor( userdata.data, data );
	else if ( data ) uf::stl::memcpy( userdata.data, data, requestedLen );
	else memset( userdata.data, 0, requestedLen );
	return userdata;
}
void uf::userdata::destroy( uf::MemoryPool& requestedMemoryPool, pod::Userdata& userdata ) {
	if ( !userdata.data ) return;
	auto& trait = uf::userdata::getTrait( userdata.type );
	if ( userdata.type != UF_USERDATA_CTTI(void) ) trait.destructor( userdata.data );
#if UF_MEMORYPOOL_INVALID_FREE
	uf::MemoryPool& memoryPool = requestedMemoryPool.size() > 0 ? requestedMemoryPool : uf::memory_pool::global;
	memoryPool.free( userdata.data, size(userdata.len) );
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( requestedMemoryPool.size() > 0 ) memoryPool = &requestedMemoryPool;
	else if ( uf::memory_pool::global.size() > 0 ) memoryPool = &uf::memory_pool::global;

	if ( memoryPool ) memoryPool->free( userdata.data, size(userdata.len) );
	else uf::allocator::free_m(userdata.data);
#endif
	userdata.len = 0;
	userdata.data = NULL;
	userdata.type = UF_USERDATA_CTTI(void);
}
pod::Userdata uf::userdata::copy( uf::MemoryPool& requestedMemoryPool, const pod::Userdata& userdata ) {
	if ( !userdata.data || userdata.len <= 0 ) return {};
	return uf::userdata::create( requestedMemoryPool, userdata.len, userdata.data, userdata.type );
}

const pod::UserdataTraits& uf::userdata::getTrait( UF_USERDATA_CTTI_TYPE type ) {
	std::lock_guard<std::mutex> lock( ::traitsMutex );
	auto it = uf::userdata::traits.find( type );
	return it != uf::userdata::traits.end() ? it->second : ::none; // (an element's place outlives the map growing)
}
const pod::UserdataTraits& uf::userdata::addTrait( UF_USERDATA_CTTI_TYPE type, const uf::stl::string& name, void (*constructor)(void*, const void*), void (*destructor)(void*) ) {
	std::lock_guard<std::mutex> lock( ::traitsMutex );
	auto& trait = uf::userdata::traits[type];
	if ( !trait.destructor ) {
		trait.name = name;
		trait.constructor = constructor;
		trait.destructor = destructor;
	}
	return trait;
}

// 	C-tor

// 	Initializes POD
uf::Userdata::Userdata( size_t len, const void* data, UF_USERDATA_CTTI_TYPE type ) {
	if ( len && data ) this->create( len, data, type );
}
// a copy of a POD's
uf::Userdata::Userdata( const pod::Userdata& userdata ) {
	this->create( userdata.len, userdata.data, userdata.type );
}
// Move c-tor
uf::Userdata::Userdata( Userdata&& move ) noexcept : aliased(move.aliased), m_pod(move.m_pod) {
	move.m_pod = {};
	move.aliased = false;
}
// Copy c-tor
uf::Userdata::Userdata( const Userdata& userdata ) {
	this->copy( userdata );
}

// 	Creates the POD
pod::Userdata& uf::Userdata::create( size_t len, const void* data, UF_USERDATA_CTTI_TYPE type ) {
	if ( len <= 0 ) return this->m_pod;
	this->destroy();
	return this->m_pod = uf::userdata::create( len, data, type );
}
void uf::Userdata::move( Userdata& moved ) {
	if ( &moved == this ) return;
	this->destroy();
	this->m_pod = moved.m_pod;
	this->aliased = moved.aliased;
	moved.m_pod = {};
	moved.aliased = false;
}
void uf::Userdata::move( Userdata&& moved ) {
	this->move( moved );
}
void uf::Userdata::copy( const Userdata& userdata ) {
	if ( &userdata == this ) return;
	if ( !userdata.m_pod.data || !userdata.m_pod.len ) { this->destroy(); return; }
	this->create( userdata.m_pod.len, userdata.m_pod.data, userdata.m_pod.type );
}
// 	D-tor
uf::Userdata::~Userdata() noexcept {
	this->destroy();
}
// 	Destroys the POD
void uf::Userdata::destroy() {
	if ( !this->aliased ) uf::userdata::destroy( this->m_pod );
	this->m_pod = {};
	this->aliased = false;
}
// 	POD access
// 	Returns a reference of POD
uf::Userdata::pod_t& uf::Userdata::data() {
	return this->m_pod;
}
// 	Returns a const-reference of POD
const uf::Userdata::pod_t& uf::Userdata::data() const {
	return this->m_pod;
}
size_t uf::Userdata::size() const { return this->m_pod.len; }
UF_USERDATA_CTTI_TYPE uf::Userdata::type() const { return this->m_pod.type; }
// 	Validity checks
bool uf::Userdata::initialized() const {
	return this->m_pod.len > 0 && this->m_pod.data;
}
// Overloaded ops
uf::Userdata::operator void*() {
	return this->m_pod.data;
}
uf::Userdata::operator void*() const {
	return this->m_pod.data;
}

uf::Userdata::operator bool() const {
	return this->initialized();
}

uf::Userdata& uf::Userdata::operator=( const pod::Userdata& userdata ) {
	this->create( userdata.len, userdata.data, userdata.type );
	return *this;
}
uf::Userdata& uf::Userdata::operator=( Userdata&& move ) {
	this->move( move );
	return *this;
}
uf::Userdata& uf::Userdata::operator=( const Userdata& copy ) {
	this->copy( copy );
	return *this;
}
