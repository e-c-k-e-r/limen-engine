#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <optional>
#include <type_traits>
#include <utility>
#include <new>

namespace uf { class Entity; }

// a struct's properties: each field's JSON path, its allowed values, and what a change of it rebuilds
// the struct is the runtime truth; JSON is its storage: load reads it, save writes what differs from the defaults
//
//	const uf::property::Table& Metadata::properties() {
//		using Self = Metadata;
//		static const auto table = uf::property::table<Self>( "light", {
//			UF_PROPERTY( power, "light.power", "how bright" ).min( 0 ),
//			UF_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
//			UF_PROPERTY( renderer.mode, "system.renderer.mode", "when its shadow map is drawn" ).among( { "in-range", "round robin", "once" } ),
//		} );
//		return table;
//	}
#if UF_ENV_DREAMCAST
// no inspector on the dreamcast: descriptions are dropped
#define UF_PROPERTY( member, name, ... ) uf::property::field<Self>( []( Self& self ) -> decltype(auto) { return ( self.member ); }, name )
#else
#define UF_PROPERTY( member, ... ) uf::property::field<Self>( []( Self& self ) -> decltype(auto) { return ( self.member ); }, __VA_ARGS__ )
#endif

namespace uf {
	namespace property {
		enum class Kind : uint8_t { BOOL, INT, UINT, FLOAT, STRING, VECTOR, LIST, OTHER };

		// how a C++ type is read from JSON, written to it, and compared
		struct Codec {
			Kind kind = Kind::OTHER;
			const char* type = ""; // what the inspector shows it as: "float", "vec3", "list<float>", ...
			bool (*read)( void* field, const ext::json::Value& json ) = nullptr; // false: wrong json kind, field unchanged
			void (*write)( const void* field, ext::json::Value& json ) = nullptr;
			bool (*equal)( const void* a, const void* b ) = nullptr;
			// a set's read, unlike a load's: null takes the fallback so get's output reads back as it was, unset values too; none: same as read
			bool (*assign)( void* field, const void* fallback, const ext::json::Value& json ) = nullptr;
			// its bytes as a description stores them, see uf::property::bytes; unpack false: malformed
			void (*pack)( const void* field, uf::stl::writer& ) = nullptr;
			bool (*unpack)( void* field, uf::stl::reader& ) = nullptr;
			// vectors only: component count, and copying the masked components over
			uint8_t components = 0;
			void (*merge)( void* field, const void* from, uint8_t mask ) = nullptr;
		};
		template<typename T, typename = void> struct CodecOf; // specialized below for what can be a property
		template<typename T> const Codec& codecOf() { static const Codec codec = CodecOf<T>::make(); return codec; }
		inline void emptyList( ext::json::Value& json ) { static_cast<ext::json::base_value&>( json ) = ext::json::base_value::array(); } // [] when empty, not null
		// a set's read of a value copied whole: null takes the fallback
		template<typename T> bool assignWhole( void* f, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return codecOf<T>().read( f, j );
			*(T*) f = *(const T*) fallback;
			return true;
		}

		// pack/unpack encoding: floats raw, aligned to their size up to 4 since the dreamcast reads values in place and faults on a misaligned read;
		// little-endian everywhere; integers, counts and lengths as varints, zigzag when signed so any width matches; strings and msgpack json length-prefixed
		namespace bytes {
			template<typename T> void put( uf::stl::writer& w, const T& v ) {
				if constexpr ( std::is_same_v<T, bool> ) w.u8( v ? 1 : 0 );
				else if constexpr ( std::is_enum_v<T> ) put( w, (std::underlying_type_t<T>) v );
				else if constexpr ( std::is_floating_point_v<T> ) { w.pad( sizeof( T ) < 4 ? sizeof( T ) : 4 ); w.bytes( &v, sizeof( T ) ); }
				else if constexpr ( std::is_signed_v<T> ) w.zigzag( (int64_t) v );
				else w.varint( (uint64_t) v );
			}
			template<typename T> bool get( uf::stl::reader& r, T& v ) {
				if constexpr ( std::is_same_v<T, bool> ) v = r.u8() != 0;
				else if constexpr ( std::is_enum_v<T> ) { std::underlying_type_t<T> u{}; get( r, u ); v = (T) u; }
				else if constexpr ( std::is_floating_point_v<T> ) { r.pad( sizeof( T ) < 4 ? sizeof( T ) : 4 ); r.bytes( &v, sizeof( T ) ); }
				else if constexpr ( std::is_signed_v<T> ) v = (T) r.zigzag();
				else v = (T) r.varint();
				return r.ok();
			}
			inline void put( uf::stl::writer& w, const uf::stl::string& v ) { w.string( v ); }
			inline bool get( uf::stl::reader& r, uf::stl::string& v ) { v = r.string(); return r.ok(); }
			void UF_API put( uf::stl::writer&, const ext::json::Value& );
			bool UF_API get( uf::stl::reader&, ext::json::Value& );
		}
		// codec pack/unpack through bytes::put/get
		template<typename T> void packed( const void* f, uf::stl::writer& w ) { bytes::put( w, *(const T*) f ); }
		template<typename T> bool unpacked( void* f, uf::stl::reader& r ) { return bytes::get( r, *(T*) f ); }

		// a named number: an enum stored as its value, like light.type point 1, spot 2, directional 4
		struct Name { const char* name; int64_t value; };

		struct UF_API Property {
			uf::stl::string name; // its path, dotted: "light.power"
			uf::stl::vector<uf::stl::string> path; // { "light", "power" }
			uf::stl::string description;
			uint32_t changes = 0; // owner-defined bits of what a change rebuilds, see Binding::changed
			ext::json::Value values; // allowed values: [ ... ] one of, { "min", "max" } a range, null any
			uf::stl::vector<Name> names;
			uf::stl::vector<uf::stl::string> formerly; // older dotted names: read when its own is absent, erased on write
			const Codec* codec = nullptr;
			void* (*address)( void* object ) = nullptr; // the field of an object of its table's struct
			bool derived = false; // unset values come from its model, mesh or driver at build: not recorded

			Property() = default;
			Property( const char* name, const char* description );

			Property& effects( uint32_t bits ) { changes |= bits; return *this; }
			Property& derive() { derived = true; return *this; }
			Property& min( double );
			Property& max( double );
			Property& range( double min, double max ) { return this->min( min ).max( max ); }
			Property& among( std::initializer_list<const char*> choices );
			Property& among( const ext::json::Value& choices ); // any json: true, false or "auto"
			Property& named( std::initializer_list<Name> );
			Property& was( const char* older ) { formerly.emplace_back( older ); return *this; }
			bool called( const uf::stl::string& ) const; // its name or a former one

			void* in( void* object ) const { return address( object ); }
			const void* in( const void* object ) const { return address( const_cast<void*>( object ) ); }
		};

		struct UF_API Table {
			uf::stl::string name;
			uf::stl::vector<Property> properties;
			const void* defaults = nullptr; // a default-constructed struct: what save omits
			// builds and destroys its struct in place to unpack property bytes into; zero for a table of no struct, a script's
			size_t size = 0, align = 0;
			void (*construct)( void* ) = nullptr;
			void (*destroy)( void* ) = nullptr;

			const Property* find( const uf::stl::string& name ) const;
		};

		// a struct field by its accessor; UF_PROPERTY builds one from a member path
		template<typename C, typename Get>
		Property field( Get, const char* name, const char* description = "" ) {
			using T = std::remove_cvref_t<decltype( Get{}( std::declval<C&>() ) )>;
			Property property( name, description );
			property.codec = &codecOf<T>();
			property.address = []( void* object ) -> void* { return (void*) &Get{}( *(C*) object ); };
			return property;
		}
		template<typename C>
		Table table( const char* name, std::initializer_list<Property> properties ) {
			static const C defaults{};
			Table t;
			t.name = name;
			t.properties.assign( properties.begin(), properties.end() );
			t.defaults = &defaults;
			t.size = sizeof( C );
			t.align = alignof( C );
			t.construct = []( void* at ) { ::new ( at ) C(); };
			t.destroy = []( void* at ) { ( (C*) at )->~C(); };
			return t;
		}
		// non-default properties as name hash, length and bytes: unknown ones are skipped on read, absent ones stay default
		void UF_API packAll( const Table&, const void* object, uf::stl::writer& );
		bool UF_API unpackAll( const Table&, void* object, uf::stl::reader& );

		// reads each property present in json, absent ones unchanged; `changed` gets each that differs
		void UF_API load( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// writes what differs from the defaults at their paths and erases defaults, other keys untouched; `all` writes every one
		void UF_API save( const Table&, const void* object, ext::json::Value& json, bool all = false );
		// writes what differs from `base`, the struct `json` was read as; other keys untouched
		void UF_API saveChanges( const Table&, const void* object, const void* base, ext::json::Value& json );
		// load, but absent or invalid properties reset to their defaults
		void UF_API reload( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// copies every property; `changed` gets each that differed
		void UF_API copy( const Table&, void* into, const void* from, const std::function<void(const Property&)>& changed = {} );
		// the properties under a prefix, renamed relative to it: "light.power" under "light" is "power"
		Table UF_API under( const Table&, const uf::stl::string& prefix, const uf::stl::string& name );
		// the properties renamed under a prefix, former names too: "power" under "light" is "light.power"
		Table UF_API prefixed( const Table&, const uf::stl::string& prefix, const uf::stl::string& name );
		// erases a dotted path and any parent it leaves empty
		void UF_API erase( ext::json::Value& json, const uf::stl::string& path );
		// one as json, named ones by name; null if the table has no such property
		ext::json::Value UF_API get( const Table&, const void* object, const uf::stl::string& name );
		// "" or why it failed: unknown, wrong kind, not among its values, out of range; `which` gets the property set
		// null sets the default, so get's output round-trips for an undo, unset values too
		uf::stl::string UF_API set( const Table&, void* object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr );
		bool UF_API isDefault( const Table&, const void* object, const Property& );
		// reads one as load does, named ones by name too; false: wrong kind, unchanged
		bool UF_API read( const Property&, void* object, const ext::json::Value& );
		// one as json, as get returns it
		ext::json::Value UF_API write( const Property&, const void* object );
		// its default as json; null when the table has no defaults
		ext::json::Value UF_API fallback( const Table&, const Property& );

		// shorthands for a struct with `static const uf::property::Table& properties()`
		template<typename C> concept Described = requires { C::properties(); };
		template<Described C> void load( C& object, const ext::json::Value& json ) { load( C::properties(), &object, json ); }
		template<Described C> void save( const C& object, ext::json::Value& json, bool all = false ) { save( C::properties(), &object, json, all ); }
		template<Described C> ext::json::Value get( const C& object, const uf::stl::string& name ) { return get( C::properties(), &object, name ); }
		template<Described C> uf::stl::string set( C& object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr ) { return set( C::properties(), &object, name, value, which ); }

		// a component's table on entities, see uf/engine/property/entity.h, and how a change is applied
		struct UF_API Binding {
			const Table* table = nullptr;
			void* (*of)( uf::Entity& ) = nullptr; // the entity's component, or null
			void (*changed)( uf::Entity&, const Property& ) = nullptr;
			// rewrites an older file's keys, rooted at `system`, into the table's form, once as the description is built;
			// only keys the file itself has: a prefab's come from its own file
			void (*upgrade)( ext::json::Value& ) = nullptr;
			bool recorded = true; // false: left out of an entity's record, like a graph description derived from its model
		};
		void UF_API bind( const Binding& );
		// bound tables, in bind order
		const uf::stl::vector<Binding>& UF_API bindings();
		struct Bound { const Binding* binding = nullptr; void* object = nullptr; const Property* property = nullptr; };
		// the tables of an entity's components
		uf::stl::vector<Bound> UF_API of( uf::Entity& );
		// the named property on an entity; binding null if none
		Bound UF_API find( uf::Entity&, const uf::stl::string& name );
		ext::json::Value UF_API get( uf::Entity&, const uf::stl::string& name );
		// "" or why it failed; the component's `changed` applies it
		uf::stl::string UF_API set( uf::Entity&, const uf::stl::string& name, const ext::json::Value& value );
		// as codec bytes: pack false when absent, unpack sets from them
		bool UF_API pack( uf::Entity&, const uf::stl::string& name, uf::stl::vector<uint8_t>& );
		uf::stl::string UF_API unpack( uf::Entity&, const uf::stl::string& name, const uf::stl::vector<uint8_t>& );
		// typed get: false if it has none of that name and type
		template<typename T> bool get( uf::Entity& entity, const uf::stl::string& name, T& out ) {
			const auto bound = find( entity, name );
			const auto& codec = codecOf<T>();
			if ( !bound.property ) return false;
			if ( bound.property->codec == &codec ) { out = *(const T*) bound.property->in( bound.object ); return true; }
			// same type from another library's codec
			if ( bound.property->codec->kind != codec.kind || std::strcmp( bound.property->codec->type, codec.type ) != 0 ) return false;
			uf::stl::vector<uint8_t> bytes;
			uf::stl::writer w( bytes );
			bound.property->codec->pack( bound.property->in( bound.object ), w );
			uf::stl::reader r( bytes.data(), bytes.size() );
			return codec.unpack( &out, r );
		}

		// an unset number is a NaN, like a body's gravity deferring to the world's; tested by bits since -ffast-math on the dreamcast folds x != x to false
		template<typename T> bool isUnset( const T& x ) {
			if constexpr ( std::is_same_v<T, float> ) { uint32_t bits; std::memcpy( &bits, &x, sizeof bits ); return ( bits & 0x7FFFFFFFu ) > 0x7F800000u; }
			else if constexpr ( std::is_same_v<T, double> ) { uint64_t bits; std::memcpy( &bits, &x, sizeof bits ); return ( bits & 0x7FFFFFFFFFFFFFFFull ) > 0x7FF0000000000000ull; }
			else return false;
		}

		// the codecs
		template<> struct CodecOf<bool> {
			static Codec make() { return { Kind::BOOL, "bool",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_boolean() && !j.is_number() ) return false; *(bool*) f = j.is_boolean() ? j.get<bool>() : j.get<double>() != 0; return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const bool*) f; },
				[]( const void* a, const void* b ) { return *(const bool*) a == *(const bool*) b; }, &assignWhole<bool>, &packed<bool>, &unpacked<bool> }; }
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>>> {
			static Codec make() {
				constexpr Kind kind = std::is_floating_point_v<T> ? Kind::FLOAT : std::is_signed_v<T> ? Kind::INT : Kind::UINT;
				return { kind, std::is_floating_point_v<T> ? "float" : std::is_signed_v<T> ? "int" : "uint",
					[]( void* f, const ext::json::Value& j ) { if ( !j.is_number() && !j.is_boolean() ) return false; *(T*) f = j.is_boolean() ? (T) j.get<bool>() : std::is_floating_point_v<T> ? (T) j.get<double>() : j.is_number_float() ? (T) j.get<double>() : std::is_signed_v<T> ? (T) j.get<int64_t>() : (T) j.get<uint64_t>(); return true; },
					[]( const void* f, ext::json::Value& j ) { if ( isUnset( *(const T*) f ) ) j = ext::json::Value(); else j = *(const T*) f; }, // unset: null
					[]( const void* a, const void* b ) { return *(const T*) a == *(const T*) b || ( isUnset( *(const T*) a ) && isUnset( *(const T*) b ) ); }, &assignWhole<T>, &packed<T>, &unpacked<T> }; // NaNs compared by bits
			}
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_enum_v<T>>> {
			using U = std::underlying_type_t<T>;
			static Codec make() { Codec c = CodecOf<U>::make(); return c; } // an enum as its underlying number
		};
		template<> struct CodecOf<uf::stl::string> {
			static Codec make() { return { Kind::STRING, "string",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_string() ) return false; *(uf::stl::string*) f = j.get<uf::stl::string>(); return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const uf::stl::string*) f; },
				[]( const void* a, const void* b ) { return *(const uf::stl::string*) a == *(const uf::stl::string*) b; }, &assignWhole<uf::stl::string>, &packed<uf::stl::string>, &unpacked<uf::stl::string> }; }
		};
		template<typename T, size_t N> struct CodecOf<pod::Vector<T,N>> {
			static Codec make() {
				static const char* types[] = { "vec0", "vec1", "vec2", "vec3", "vec4" };
				Codec codec = { Kind::VECTOR, N <= 4 ? types[N] : "vec",
					[]( void* f, const ext::json::Value& j ) { // fewer elements keep the rest, a 3-element ambient sets an RGBA's colour; null keeps one, like a camera's limits [ null, -1, null ]
						if ( !j.is_array() || j.empty() ) return false;
						const size_t n = std::min<size_t>( N, j.size() );
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_number() && !j[i].is_boolean() && !j[i].is_null() ) return false;
						auto& v = *(pod::Vector<T,N>*) f;
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_null() ) v[i] = j[i].is_boolean() ? (T) j[i].template get<bool>() : (T) j[i].template get<double>();
						return true;
					},
					// unset components are written null and compare equal
					[]( const void* f, ext::json::Value& j ) { const auto& v = *(const pod::Vector<T,N>*) f; emptyList( j ); for ( size_t i = 0; i < N; ++i ) { if ( isUnset( v[i] ) ) j.emplace_back(); else j.emplace_back( v[i] ); } },
					[]( const void* a, const void* b ) { const auto& x = *(const pod::Vector<T,N>*) a; const auto& y = *(const pod::Vector<T,N>*) b; for ( size_t i = 0; i < N; ++i ) if ( !( x[i] == y[i] ) && !( isUnset( x[i] ) && isUnset( y[i] ) ) ) return false; return true; },
					// null takes the fallback: a gravity of [ null, null, null ] is the world's again
					[]( void* f, const void* fallback, const ext::json::Value& j ) {
						if ( j.is_null() ) { *(pod::Vector<T,N>*) f = *(const pod::Vector<T,N>*) fallback; return true; }
						if ( !codecOf<pod::Vector<T,N>>().read( f, j ) ) return false;
						for ( size_t i = 0; i < std::min<size_t>( N, j.size() ); ++i ) if ( j[i].is_null() ) ( *(pod::Vector<T,N>*) f )[i] = ( *(const pod::Vector<T,N>*) fallback )[i];
						return true;
					},
					[]( const void* f, uf::stl::writer& w ) { const auto& v = *(const pod::Vector<T,N>*) f; for ( size_t i = 0; i < N; ++i ) bytes::put( w, v[i] ); },
					[]( void* f, uf::stl::reader& r ) { auto& v = *(pod::Vector<T,N>*) f; for ( size_t i = 0; i < N; ++i ) bytes::get( r, v[i] ); return r.ok(); } };
				codec.components = (uint8_t) std::min<size_t>( N, 8 );
				codec.merge = []( void* f, const void* from, uint8_t mask ) { auto& v = *(pod::Vector<T,N>*) f; const auto& o = *(const pod::Vector<T,N>*) from; for ( size_t i = 0; i < N && i < 8; ++i ) if ( mask & ( 1u << i ) ) v[i] = o[i]; };
				return codec;
			}
		};
		// true, false, or "auto" to leave it to its user
		enum class Toggle : uint8_t { OFF, ON, AUTO };
		template<> struct CodecOf<Toggle> {
			static Codec make() { return { Kind::OTHER, "bool or auto",
				[]( void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<uf::stl::string>() != "auto" ) return false; *(Toggle*) f = Toggle::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(Toggle*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? Toggle::ON : Toggle::OFF;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const Toggle v = *(const Toggle*) f; if ( v == Toggle::AUTO ) j = "auto"; else j = v == Toggle::ON; },
				[]( const void* a, const void* b ) { return *(const Toggle*) a == *(const Toggle*) b; }, &assignWhole<Toggle>, &packed<Toggle>, &unpacked<Toggle> }; }
		};
		// raw json for what is a description rather than a value, like a post stack: stored verbatim
		template<> struct CodecOf<ext::json::Value> {
			static Codec make() { return { Kind::OTHER, "json",
				[]( void* f, const ext::json::Value& j ) { *(ext::json::Value*) f = j; return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const ext::json::Value*) f; },
				[]( const void* a, const void* b ) { return (const ext::json::base_value&) *(const ext::json::Value*) a == (const ext::json::base_value&) *(const ext::json::Value*) b; },
				nullptr, &packed<ext::json::Value>, &unpacked<ext::json::Value> }; }
		};
		// lists: a C array needs every element, a vector takes any length
		template<typename T, size_t N> struct CodecOf<T[N]> {
			static Codec make() { return { Kind::LIST, "list",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_array() || j.size() != N ) return false;
					T read[N]; for ( size_t i = 0; i < N; ++i ) { read[i] = ( (T*) f )[i]; if ( !codecOf<T>().read( &read[i], j[i] ) ) return false; }
					for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = read[i];
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { emptyList( j ); for ( size_t i = 0; i < N; ++i ) codecOf<T>().write( &( (const T*) f )[i], j.emplace_back() ); },
				[]( const void* a, const void* b ) { for ( size_t i = 0; i < N; ++i ) if ( !codecOf<T>().equal( &( (const T*) a )[i], &( (const T*) b )[i] ) ) return false; return true; },
				[]( void* f, const void* fallback, const ext::json::Value& j ) { if ( !j.is_null() ) return codecOf<T[N]>().read( f, j ); for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = ( (const T*) fallback )[i]; return true; },
				[]( const void* f, uf::stl::writer& w ) { for ( size_t i = 0; i < N; ++i ) codecOf<T>().pack( &( (const T*) f )[i], w ); },
				[]( void* f, uf::stl::reader& r ) { for ( size_t i = 0; i < N; ++i ) if ( !codecOf<T>().unpack( &( (T*) f )[i], r ) ) return false; return true; } }; }
		};
		template<typename T> struct CodecOf<uf::stl::vector<T>> {
			static Codec make() { return { Kind::LIST, "list",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_array() ) return false;
					uf::stl::vector<T> read( j.size() );
					for ( size_t i = 0; i < j.size(); ++i ) if ( !codecOf<T>().read( &read[i], j[i] ) ) return false;
					*(uf::stl::vector<T>*) f = std::move( read );
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const auto& v = *(const uf::stl::vector<T>*) f; emptyList( j ); for ( const auto& x : v ) codecOf<T>().write( &x, j.emplace_back() ); },
				[]( const void* a, const void* b ) {
					const auto& x = *(const uf::stl::vector<T>*) a; const auto& y = *(const uf::stl::vector<T>*) b;
					if ( x.size() != y.size() ) return false;
					for ( size_t i = 0; i < x.size(); ++i ) if ( !codecOf<T>().equal( &x[i], &y[i] ) ) return false;
					return true;
				}, &assignWhole<uf::stl::vector<T>>,
				[]( const void* f, uf::stl::writer& w ) { const auto& v = *(const uf::stl::vector<T>*) f; w.varint( v.size() ); for ( const auto& x : v ) codecOf<T>().pack( &x, w ); },
				[]( void* f, uf::stl::reader& r ) {
					const size_t n = (size_t) r.varint();
					if ( !r.ok() || n > r.remaining() ) return false; // each element is at least a byte
					uf::stl::vector<T> read( n );
					for ( auto& x : read ) if ( !codecOf<T>().unpack( &x, r ) ) return false;
					*(uf::stl::vector<T>*) f = std::move( read );
					return true;
				} }; }
		};
		// a pair as a two-element list
		template<typename A, typename B> struct CodecOf<std::pair<A, B>> {
			using Pair = std::pair<A, B>;
			static Codec make() { return { Kind::LIST, "pair",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_array() || j.size() != 2 ) return false;
					Pair read = *(const Pair*) f;
					if ( !codecOf<A>().read( &read.first, j[0] ) || !codecOf<B>().read( &read.second, j[1] ) ) return false;
					*(Pair*) f = std::move( read );
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const auto& p = *(const Pair*) f; emptyList( j ); codecOf<A>().write( &p.first, j.emplace_back() ); codecOf<B>().write( &p.second, j.emplace_back() ); },
				[]( const void* a, const void* b ) { const auto& x = *(const Pair*) a; const auto& y = *(const Pair*) b; return codecOf<A>().equal( &x.first, &y.first ) && codecOf<B>().equal( &x.second, &y.second ); }, &assignWhole<Pair>,
				[]( const void* f, uf::stl::writer& w ) { const auto& p = *(const Pair*) f; codecOf<A>().pack( &p.first, w ); codecOf<B>().pack( &p.second, w ); },
				[]( void* f, uf::stl::reader& r ) { auto& p = *(Pair*) f; return codecOf<A>().unpack( &p.first, r ) && codecOf<B>().unpack( &p.second, r ); } }; }
		};
		// optional: its value or null; packed as a flag byte, then the value
		template<typename T> struct CodecOf<std::optional<T>> {
			using Optional = std::optional<T>;
			static Codec make() { return { Kind::OTHER, "optional",
				[]( void* f, const ext::json::Value& j ) {
					if ( j.is_null() ) { ( (Optional*) f )->reset(); return true; }
					T read = *(const Optional*) f ? **(const Optional*) f : T{};
					if ( !codecOf<T>().read( &read, j ) ) return false;
					*(Optional*) f = std::move( read );
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const auto& o = *(const Optional*) f; if ( o ) codecOf<T>().write( &*o, j ); else j = ext::json::Value(); },
				[]( const void* a, const void* b ) { const auto& x = *(const Optional*) a; const auto& y = *(const Optional*) b; return x.has_value() == y.has_value() && ( !x || codecOf<T>().equal( &*x, &*y ) ); }, &assignWhole<Optional>,
				[]( const void* f, uf::stl::writer& w ) { const auto& o = *(const Optional*) f; w.u8( o ? 1 : 0 ); if ( o ) codecOf<T>().pack( &*o, w ); },
				[]( void* f, uf::stl::reader& r ) {
					auto& o = *(Optional*) f;
					if ( !r.u8() ) { o.reset(); return r.ok(); }
					T read{};
					if ( !codecOf<T>().unpack( &read, r ) ) return false;
					o = std::move( read );
					return true;
				} }; }
		};
		// string-keyed maps as json objects; packed in key order so an unordered map's bytes do not depend on its filling
		template<typename Map> struct MapCodec {
			using T = typename Map::mapped_type;
			static uf::stl::vector<const typename Map::value_type*> ordered( const Map& m ) {
				uf::stl::vector<const typename Map::value_type*> out;
				out.reserve( m.size() );
				for ( const auto& entry : m ) out.emplace_back( &entry );
				if constexpr ( !std::is_same_v<Map, uf::stl::map<uf::stl::string, T>> ) std::sort( out.begin(), out.end(), []( const auto* a, const auto* b ) { return a->first < b->first; } );
				return out;
			}
			static Codec make() { return { Kind::OTHER, "map",
				[]( void* f, const ext::json::Value& j ) {
					if ( !j.is_object() ) return false;
					Map read;
					for ( const auto& [ key, value ] : ( (const ext::json::base_value&) j ).items() ) if ( !codecOf<T>().read( &read[key], (const ext::json::Value&) value ) ) return false;
					*(Map*) f = std::move( read );
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { j = ext::json::Value(); static_cast<ext::json::base_value&>( j ) = ext::json::base_value::object(); for ( const auto& [ key, value ] : *(const Map*) f ) codecOf<T>().write( &value, j[key] ); },
				[]( const void* a, const void* b ) {
					const auto& x = *(const Map*) a; const auto& y = *(const Map*) b;
					if ( x.size() != y.size() ) return false;
					for ( const auto& [ key, value ] : x ) { const auto found = y.find( key ); if ( found == y.end() || !codecOf<T>().equal( &value, &found->second ) ) return false; }
					return true;
				}, &assignWhole<Map>,
				[]( const void* f, uf::stl::writer& w ) { const auto& m = *(const Map*) f; w.varint( m.size() ); for ( const auto* entry : ordered( m ) ) { w.string( entry->first ); codecOf<T>().pack( &entry->second, w ); } },
				[]( void* f, uf::stl::reader& r ) {
					const size_t n = (size_t) r.varint();
					if ( !r.ok() || n > r.remaining() ) return false;
					Map read;
					for ( size_t i = 0; i < n; ++i ) { auto key = r.string(); if ( !r.ok() || !codecOf<T>().unpack( &read[key], r ) ) return false; }
					*(Map*) f = std::move( read );
					return true;
				} }; }
		};
		template<typename T> struct CodecOf<uf::stl::map<uf::stl::string, T>> : MapCodec<uf::stl::map<uf::stl::string, T>> {};
		template<typename T> struct CodecOf<uf::stl::unordered_map<uf::stl::string, T>> : MapCodec<uf::stl::unordered_map<uf::stl::string, T>> {};
		// a struct with its own table as a json object, absent properties unchanged: a body's media
		template<typename T> struct CodecOf<T, std::enable_if_t<Described<T>>> {
			static Codec make() { return { Kind::OTHER, "object",
				[]( void* f, const ext::json::Value& j ) { if ( !j.is_object() ) return false; load( T::properties(), f, j ); return true; },
				[]( const void* f, ext::json::Value& j ) { j = ext::json::Value(); save( T::properties(), f, j, true ); },
				[]( const void* a, const void* b ) { for ( const auto& property : T::properties().properties ) if ( !property.codec->equal( property.in( a ), property.in( b ) ) ) return false; return true; }, &assignWhole<T>,
				[]( const void* f, uf::stl::writer& w ) { packAll( T::properties(), f, w ); },
				[]( void* f, uf::stl::reader& r ) { return unpackAll( T::properties(), f, r ); } }; }
		};
	}
}
