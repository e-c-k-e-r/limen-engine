#pragma once

#include <limen/config.h>

#include <limen/utils/memory/pool.h>

#include <stdint.h>
#include <cstddef>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <algorithm>
#include <functional>
#include <typeindex>
#include <type_traits>
#include <utility>

#define LIMEN_USERDATA_CTTI_TYPE TYPE_HASH_T // size_t
#define LIMEN_USERDATA_CTTI(T) TYPE_HASH(T)

namespace pod {
	struct LIMEN_API Userdata {
		size_t len = 0;
		LIMEN_USERDATA_CTTI_TYPE type = LIMEN_USERDATA_CTTI(void);
		void* data = NULL;
	};

	struct LIMEN_API UserdataTraits {
		limen::stl::string name = "";
		void (*constructor)(void*, const void*) = NULL; // null: the type cannot be copied
		void (*destructor)(void*) = NULL;
	};
}

namespace limen {
	namespace userdata {
		extern LIMEN_API limen::stl::unordered_map<LIMEN_USERDATA_CTTI_TYPE, pod::UserdataTraits> traits;

		extern LIMEN_API limen::MemoryPool memoryPool;
		extern LIMEN_API bool autoValidate;

		pod::Userdata LIMEN_API create( size_t len, const void* data = NULL, LIMEN_USERDATA_CTTI_TYPE = LIMEN_USERDATA_CTTI(void) );
		void LIMEN_API destroy( pod::Userdata& userdata );
		pod::Userdata LIMEN_API copy( const pod::Userdata& userdata );

		template<typename T> pod::Userdata create();
		template<typename T> pod::Userdata create( const T& data );
		template<typename T> pod::Userdata create( T&& data );
		template<typename T> T& get( pod::Userdata& userdata, bool validate = limen::userdata::autoValidate );
		template<typename T> const T& get( const pod::Userdata& userdata, bool validate = limen::userdata::autoValidate );
		template<typename T> bool is( const pod::Userdata& userdata );

		// usage with MemoryPool
		pod::Userdata LIMEN_API create( limen::MemoryPool&, size_t len, const void* data = NULL, LIMEN_USERDATA_CTTI_TYPE = LIMEN_USERDATA_CTTI(void) );
		template<typename T> pod::Userdata create( limen::MemoryPool& );
		template<typename T> pod::Userdata create( limen::MemoryPool&, const T& data );
		template<typename T> pod::Userdata create( limen::MemoryPool&, T&& data );
		void LIMEN_API destroy( limen::MemoryPool&, pod::Userdata& userdata );
		pod::Userdata LIMEN_API copy( limen::MemoryPool&, const pod::Userdata& userdata );

		size_t LIMEN_API size( size_t size, size_t padding = 0 );

		template<typename T> void construct( void* dst, const void* src );
		template<typename T> void destruct( void* p );

		// the traits are read by any thread (the asset thread makes userdata too): a type's are registered once, its first create, under a lock
		const pod::UserdataTraits& LIMEN_API getTrait( LIMEN_USERDATA_CTTI_TYPE type );
		const pod::UserdataTraits& LIMEN_API addTrait( LIMEN_USERDATA_CTTI_TYPE type, const limen::stl::string& name, void (*constructor)(void*, const void*), void (*destructor)(void*) );
		template<typename T> const pod::UserdataTraits& registerTrait();
		// forgets the traits whose functions `in` says are a closing module's: a userdata of their type left over is freed without a destructor
		size_t LIMEN_API forget( const std::function<bool( const void* )>& in );
	}
}

namespace limen {
	// Provides operations for POD Userdata: what it holds is its own, or aliased (someone else's, never freed by it)
	class LIMEN_API Userdata {
	public:
	// 	Easily access POD's type
		typedef pod::Userdata pod_t;
		bool aliased = false;
	protected:
	// 	POD storage
		Userdata::pod_t m_pod = {};
	public:
	// 	C-tor
		Userdata( size_t len = 0, const void* data = NULL, LIMEN_USERDATA_CTTI_TYPE = LIMEN_USERDATA_CTTI(void) ); 	// initializes POD to default
		Userdata( const pod::Userdata& ); 						// a copy of a POD's
		Userdata( Userdata&& move ) noexcept; 					// Move c-tor
		Userdata( const Userdata& copy ); 						// Copy c-tor: its own copy, an aliased one's too

		pod::Userdata& create( size_t len, const void* data = NULL, LIMEN_USERDATA_CTTI_TYPE = LIMEN_USERDATA_CTTI(void) );
		void move( Userdata& move );
		void move( Userdata&& move );
		void copy( const Userdata& copy ); 						// its own copy of what the other holds, or nothing
	// 	D-tor
		~Userdata() noexcept;
		void destroy(); 										// frees what it owns, lets go of what it aliases
	// 	POD access
		Userdata::pod_t& data(); 								// 	Returns a reference of POD
		const Userdata::pod_t& data() const; 					// 	Returns a const-reference of POD
		size_t size() const;
		LIMEN_USERDATA_CTTI_TYPE type() const;
		// 	Validity checks
		bool initialized() const;
	// 	Variadic construction
		template<typename T> pod::Userdata& create();
		template<typename T> pod::Userdata& create( const T& data );
		template<typename T> pod::Userdata& create( T&& data );
		template<typename T> T& get( bool = limen::userdata::autoValidate );
		template<typename T> const T& get( bool = limen::userdata::autoValidate ) const;

		template<typename T> bool is() const;
		template<typename T> inline T& as() { return get<T>(); }
		template<typename T> inline const T& as() const { return get<T>(); }

		template<typename T> void alias( T& );
	// 	Overloaded ops
		operator void*();
		operator void*() const;

		operator bool() const;

		Userdata& operator=( const pod::Userdata& pointer );
		Userdata& operator=( Userdata&& move );
		Userdata& operator=( const Userdata& copy );
	};
}

#include "userdata.inl"
