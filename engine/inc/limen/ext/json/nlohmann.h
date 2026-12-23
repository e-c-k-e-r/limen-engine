#pragma once

#include <limen/config.h>

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/map.h>

#include <type_traits>

#if !LIMEN_EXCEPTIONS
	#define JSON_NOEXCEPTION 1
#endif
#if !LIMEN_RTTI
	#define JSON_HAS_STATIC_RTTI 0
#endif

#if LIMEN_ENV_DREAMCAST
	#define JSON_NO_IO // no iostreams on the console
	#define JSON_ASSERT(x) ((void) 0) // its own invariants: their text is ~60 KB, each the function's whole template name

	namespace std {
		using ::snprintf;
		using ::strtoull;
		using ::strtoll;
		using ::strtold;
	}
#endif

#include <nlohmann/json.hpp>

namespace ext {
	namespace json {
		// JSON built since the program started: each allocation a value makes on the heap (an object, an array, a string, their members), each
		// document read (ext::json::decode)
		struct Built { size_t allocations = 0, parses = 0; };
		Built LIMEN_API built();
		void LIMEN_API allocated();
		void LIMEN_API parsed();
		// a value's allocator: limen::Allocator, each allocation counted (built)
		template<class T> struct Allocator : limen::Allocator<T> {
			Allocator() = default;
			template<class U> constexpr Allocator( const Allocator<U>& ) noexcept {}
			T* allocate( size_t n ) { ext::json::allocated(); return limen::Allocator<T>::allocate( n ); }
		};

		// a value's own members besides nlohmann's: basic_json derives from this (its CustomBaseClass), each given the value it is called on
		struct Helpers {
			// what it can be read as: strict, a number of that kind only (an integer for an int, a float for a float)
			template<typename T, typename Self> bool is( this const Self& self, bool strict = false ) {
				if constexpr ( std::is_same_v<T, bool> ) return self.is_boolean();
				else if constexpr ( std::is_floating_point_v<T> ) return strict ? self.is_number_float() : self.is_number();
				else if constexpr ( std::is_integral_v<T> && std::is_signed_v<T> ) return strict ? self.is_number_integer() : self.is_number();
				else if constexpr ( std::is_integral_v<T> ) return strict ? self.is_number_unsigned() : self.is_number();
				else if constexpr ( std::is_same_v<T, limen::stl::string> ) return self.is_string();
				else if constexpr ( std::is_same_v<T, limen::stl::vector<limen::stl::string>> ) return self.is_array();
				else static_assert( sizeof( T ) == 0, "is<T>: not something a value is read as" );
			}
			// as T, or T's default when it is not one; a bool also from what it is (a number not 0, a string, an object or a list not empty)
			template<typename T, typename Self> T as( this const Self& self ) {
				if constexpr ( std::is_same_v<T, bool> ) {
					if ( self.is_boolean() ) return self.template get<bool>();
					if ( self.is_number() ) return self.template get<double>() != 0;
					if ( self.is_string() ) return !self.template get_ref<const typename Self::string_t&>().empty();
					if ( self.is_object() || self.is_array() ) return !self.empty();
					return false;
				}
				else return self.template is<T>( false ) ? self.template get<T>() : T();
			}
			template<typename T, typename Self> T as( this const Self& self, const T& fallback ) { return self.template is<T>( false ) ? self.template get<T>() : fallback; }

			template<typename Self> Self& reserve( this Self& self, size_t n ) {
				if ( auto* array = self.template get_ptr<typename Self::array_t*>() ) array->reserve( n );
				return self;
			}

			template<typename Self> bool isTable( this const Self& self ) { return self.is_array() || self.is_object(); }
			template<typename Self> bool isObject( this const Self& self ) { return self.is_object(); }
			template<typename Self> bool isArray( this const Self& self ) { return self.is_array(); }
			template<typename Self> bool isNull( this const Self& self ) { return self.is_null(); }
		};

		// nlohmann's own value, with Helpers: every value in a document is one
		using Value = nlohmann::basic_json<
			limen::stl::map,
			limen::stl::vector,
			limen::stl::string,
			bool,
			int64_t,
			uint64_t,
			double, // (64-bit on the Dreamcast too, -m4-single)
			ext::json::Allocator,
			nlohmann::adl_serializer,
			std::vector<std::uint8_t>,
			ext::json::Helpers
		>;

		inline bool isTable( const Value& v ) { return v.is_array() || v.is_object(); }
		inline bool isObject( const Value& v ) { return v.is_object(); }
		inline bool isArray( const Value& v ) { return v.is_array(); }
		inline bool isNull( const Value& v ) { return v.is_null(); }

		inline Value array() { return Value::array(); }
		inline Value object() { return Value::object(); }
		inline Value null() { return Value(); }
		Value& LIMEN_API reserve( Value& value, size_t size );

		limen::stl::vector<limen::stl::string> LIMEN_API keys( const Value& v );
	}
}
