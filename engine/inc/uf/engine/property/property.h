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

// a struct's properties: each of its fields as it is said on disk (its JSON path), what it may be, and what a change of it makes again.
// The struct is what is true while running; JSON is where it is kept: read in by load, written out by save (only what differs from the struct's defaults)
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
// (no inspector there: a property's description is not kept)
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
			bool (*read)( void* field, const ext::json::Value& json ) = nullptr; // false: the JSON is not one (the field is kept)
			void (*write)( const void* field, ext::json::Value& json ) = nullptr;
			bool (*equal)( const void* a, const void* b ) = nullptr;
			// a set's read (not a load's): a null, or a vector's null, is the fallback's (its default's), so what was written is read back as it was, one not said too
			// (none: as read)
			bool (*assign)( void* field, const void* fallback, const ext::json::Value& json ) = nullptr;
			// its bytes, as a description keeps it (uf::stl::writer / reader: see uf::property::bytes), and read back; false: they are not one
			void (*pack)( const void* field, uf::stl::writer& ) = nullptr;
			bool (*unpack)( void* field, uf::stl::reader& ) = nullptr;
			// vectors only: component count, and copying the masked components over
			uint8_t components = 0;
			void (*merge)( void* field, const void* from, uint8_t mask ) = nullptr;
		};
		template<typename T, typename = void> struct CodecOf; // specialized below for what can be a property
		template<typename T> const Codec& codecOf() { static const Codec codec = CodecOf<T>::make(); return codec; }
		inline void emptyList( ext::json::Value& json ) { static_cast<ext::json::base_value&>( json ) = ext::json::base_value::array(); } // ([] when it has none, not null)
		// a set's read of what is copied whole: a null is the fallback's
		template<typename T> bool assignWhole( void* f, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return codecOf<T>().read( f, j );
			*(T*) f = *(const T*) fallback;
			return true;
		}

		// what a codec's pack writes and its unpack reads: a number by its bytes from a multiple of its size (at most 4: a description's values are read
		// in place on the Dreamcast, which halts on a misaligned read; little-endian on every target), an integer, a count or a length as a varint
		// (zigzag when signed: the same on every target whatever its width), a string and JSON (msgpack) by their length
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
		// a codec's pack and unpack of what its put and get write and read
		template<typename T> void packed( const void* f, uf::stl::writer& w ) { bytes::put( w, *(const T*) f ); }
		template<typename T> bool unpacked( void* f, uf::stl::reader& r ) { return bytes::get( r, *(T*) f ); }

		// a number said by a name (an enum kept as a number: a light's type, point 1, spot 2, directional 4)
		struct Name { const char* name; int64_t value; };

		struct UF_API Property {
			uf::stl::string name; // its path, dotted: "light.power"
			uf::stl::vector<uf::stl::string> path; // { "light", "power" }
			uf::stl::string description;
			uint32_t changes = 0; // what a change of it makes again: bits its owner says (see changed)
			ext::json::Value values; // what it may be, as a setting's: [ ... ] one of them, { "min", "max" } a number between, null anything
			uf::stl::vector<Name> names;
			uf::stl::vector<uf::stl::string> formerly; // older names of it (dotted), what a file may say it by: read where its own is not said, taken out where it is written
			const Codec* codec = nullptr;
			void* (*address)( void* object ) = nullptr; // the field, of an object of its table's struct
			bool derived = false; // (what is not said of it is made of what it is as it is made, its model's, its mesh's, or what drives it sets it: not what a record keeps)

			Property() = default;
			Property( const char* name, const char* description );

			Property& effects( uint32_t bits ) { changes |= bits; return *this; }
			Property& derive() { derived = true; return *this; }
			Property& min( double );
			Property& max( double );
			Property& range( double min, double max ) { return this->min( min ).max( max ); }
			Property& among( std::initializer_list<const char*> choices );
			Property& among( const ext::json::Value& choices ); // (any JSON: true, false or "auto")
			Property& named( std::initializer_list<Name> );
			Property& was( const char* older ) { formerly.emplace_back( older ); return *this; }
			bool called( const uf::stl::string& ) const; // its name, or one it was

			void* in( void* object ) const { return address( object ); }
			const void* in( const void* object ) const { return address( const_cast<void*>( object ) ); }
		};

		struct UF_API Table {
			uf::stl::string name;
			uf::stl::vector<Property> properties;
			const void* defaults = nullptr; // a struct as it is made: what save leaves out
			// one of its struct made and unmade where it is given room (its size, aligned as it asks): what is read into it is a property's bytes
			// (none: a table not of a struct, a script's)
			size_t size = 0, align = 0;
			void (*construct)( void* ) = nullptr;
			void (*destroy)( void* ) = nullptr;

			const Property* find( const uf::stl::string& name ) const;
		};

		// a field of a struct by a function that gives it (UF_PROPERTY makes one of a member's name, nested ones too)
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
		// each of its properties' bytes that is not its default, by its name's hash and their length (a table read with what it has lost or gained since:
		// what it does not know is passed over; what is not said is its default)
		void UF_API packAll( const Table&, const void* object, uf::stl::writer& );
		bool UF_API unpackAll( const Table&, void* object, uf::stl::reader& );

		// what the JSON says of an object, each property it has (one it does not say keeps what it is); `changed` is told of each that is not what it was
		void UF_API load( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// what differs from the defaults, written into `json` at their paths; one that is its default is taken out of it (what else it has is kept). With `all`, every one is written
		void UF_API save( const Table&, const void* object, ext::json::Value& json, bool all = false );
		// what differs from `base` (another of its struct: what `json` was read as), written into `json` at their paths; the rest of it left as it says
		void UF_API saveChanges( const Table&, const void* object, const void* base, ext::json::Value& json );
		// what the JSON says of an object as all of it: one it does not say (or says as nothing it can be) is its default; `changed` is told of each that is not what it was
		void UF_API reload( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// each of `from`'s (another of its struct) into `into`; `changed` is told of each that was not the same
		void UF_API copy( const Table&, void* into, const void* from, const std::function<void(const Property&)>& changed = {} );
		// its properties under a prefix, named past it ("light.power" under "light": power): a table of that part of its struct, the same fields
		Table UF_API under( const Table&, const uf::stl::string& prefix, const uf::stl::string& name );
		// its properties put under a prefix (power under "light": light.power), their older names too: the same fields, said where another description has them
		Table UF_API prefixed( const Table&, const uf::stl::string& prefix, const uf::stl::string& name );
		// what a description says at a path (dotted) taken out of it, and what holds it when that leaves it empty
		void UF_API erase( ext::json::Value& json, const uf::stl::string& path );
		// one as JSON (by its name when it is named), null when the table has none of that name
		ext::json::Value UF_API get( const Table&, const void* object, const uf::stl::string& name );
		// "" or why not (no such property, not one of its kind, not among its values or out of its range); `which` is what was set, for its effects.
		// A null (a vector's null) is its default's: what get said of one is set back as it was (an undo's), one not said too
		uf::stl::string UF_API set( const Table&, void* object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr );
		bool UF_API isDefault( const Table&, const void* object, const Property& );
		// one read from JSON as load reads it (a named one by its name too); false: not one of its kind (it is kept)
		bool UF_API read( const Property&, void* object, const ext::json::Value& );
		// one as JSON, as get says it (a named one by its name)
		ext::json::Value UF_API write( const Property&, const void* object );
		// its default as JSON, as get says it (null: the table has no defaults)
		ext::json::Value UF_API fallback( const Table&, const Property& );

		// the same of a struct that says its own table (`static const uf::property::Table& properties()`)
		template<typename C> concept Described = requires { C::properties(); };
		template<Described C> void load( C& object, const ext::json::Value& json ) { load( C::properties(), &object, json ); }
		template<Described C> void save( const C& object, ext::json::Value& json, bool all = false ) { save( C::properties(), &object, json, all ); }
		template<Described C> ext::json::Value get( const C& object, const uf::stl::string& name ) { return get( C::properties(), &object, name ); }
		template<Described C> uf::stl::string set( C& object, const uf::stl::string& name, const ext::json::Value& value, const Property** which = nullptr ) { return set( C::properties(), &object, name, value, which ); }

		// an entity's: the tables of its components (a behavior's metadata says its table with bind, see uf/engine/property/entity.h), and what a change of one makes again
		struct UF_API Binding {
			const Table* table = nullptr;
			void* (*of)( uf::Entity& ) = nullptr; // its component of an entity, or none
			void (*changed)( uf::Entity&, const Property& ) = nullptr;
			// what an older file says (its keys as an entity's description has them: `system` its root), made as the table reads it, once, as its
			// description is built; only from what that file says itself (a prefab's keys are its own file's)
			void (*upgrade)( ext::json::Value& ) = nullptr;
			bool recorded = true; // (a record of an entity keeps what of it is not what it was made with: not a graph's description, made of its model too)
		};
		void UF_API bind( const Binding& );
		// every table bound, in the order they were
		const uf::stl::vector<Binding>& UF_API bindings();
		struct Bound { const Binding* binding = nullptr; void* object = nullptr; const Property* property = nullptr; };
		// the tables an entity has (its components that have one)
		uf::stl::vector<Bound> UF_API of( uf::Entity& );
		// the one of that name an entity has (none: binding NULL)
		Bound UF_API find( uf::Entity&, const uf::stl::string& name );
		ext::json::Value UF_API get( uf::Entity&, const uf::stl::string& name );
		// "" or why not; what was set is made again by its component's `changed`
		uf::stl::string UF_API set( uf::Entity&, const uf::stl::string& name, const ext::json::Value& value );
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

		// a number that is not said: a NaN (a body's gravity that is the world's), told by its bits (-ffast-math, the Dreamcast's, takes x != x for false)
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
					[]( const void* f, ext::json::Value& j ) { if ( isUnset( *(const T*) f ) ) j = ext::json::Value(); else j = *(const T*) f; }, // (one not said: a null)
					[]( const void* a, const void* b ) { return *(const T*) a == *(const T*) b || ( isUnset( *(const T*) a ) && isUnset( *(const T*) b ) ); }, &assignWhole<T>, &packed<T>, &unpacked<T> }; // (a NaN by its bits)
			}
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_enum_v<T>>> {
			using U = std::underlying_type_t<T>;
			static Codec make() { Codec c = CodecOf<U>::make(); return c; } // (an enum is its number: same size, same reads)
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
					[]( void* f, const ext::json::Value& j ) { // (fewer said keep the rest: an ambient of three is an RGBA's colour; a null keeps its own, a camera's limits [ null, -1, null ])
						if ( !j.is_array() || j.empty() ) return false;
						const size_t n = std::min<size_t>( N, j.size() );
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_number() && !j[i].is_boolean() && !j[i].is_null() ) return false;
						auto& v = *(pod::Vector<T,N>*) f;
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_null() ) v[i] = j[i].is_boolean() ? (T) j[i].template get<bool>() : (T) j[i].template get<double>();
						return true;
					},
					// (one not said, a body's gravity that is the world's: written as a null, and the same as another)
					[]( const void* f, ext::json::Value& j ) { const auto& v = *(const pod::Vector<T,N>*) f; emptyList( j ); for ( size_t i = 0; i < N; ++i ) { if ( isUnset( v[i] ) ) j.emplace_back(); else j.emplace_back( v[i] ); } },
					[]( const void* a, const void* b ) { const auto& x = *(const pod::Vector<T,N>*) a; const auto& y = *(const pod::Vector<T,N>*) b; for ( size_t i = 0; i < N; ++i ) if ( !( x[i] == y[i] ) && !( isUnset( x[i] ) && isUnset( y[i] ) ) ) return false; return true; },
					// (a null the fallback's: a body's gravity written [ null, null, null ] is the world's again)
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
		// on, off, or left to what it is used by ("auto": as the renderer can, as the files beside it say): true, false or "auto"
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
		// what is not a value but a description (a post stack, a list of passes): kept as it is said
		template<> struct CodecOf<ext::json::Value> {
			static Codec make() { return { Kind::OTHER, "json",
				[]( void* f, const ext::json::Value& j ) { *(ext::json::Value*) f = j; return true; },
				[]( const void* f, ext::json::Value& j ) { j = *(const ext::json::Value*) f; },
				[]( const void* a, const void* b ) { return (const ext::json::base_value&) *(const ext::json::Value*) a == (const ext::json::base_value&) *(const ext::json::Value*) b; },
				nullptr, &packed<ext::json::Value>, &unpacked<ext::json::Value> }; }
		};
		// a list: a C array (every element said) or a vector (as long as it says)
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
					if ( !r.ok() || n > r.remaining() ) return false; // (each is a byte at least)
					uf::stl::vector<T> read( n );
					for ( auto& x : read ) if ( !codecOf<T>().unpack( &x, r ) ) return false;
					*(uf::stl::vector<T>*) f = std::move( read );
					return true;
				} }; }
		};
		// two (a run's first and last, a tag's key and value): a list of them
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
		// one that is there or not (an image's Dreamcast layout, a mesh's strips): its own or null; its bytes a flag, then its own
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
		// what is kept by name: an object of them (as many as it says), each its value's; written in its keys' order (an unordered one too: the same
		// bytes however it was filled)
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
		// a struct that says its own table: an object of its properties, what it does not say kept (a body's media, each a box of water or a ladder)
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
