#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/ext/json/json.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/resolvable/resolvable.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <optional>
#include <type_traits>
#include <utility>
#include <new>

namespace limen { class Entity; }

// a struct's properties: each field's JSON path, its allowed values, and what a change of it rebuilds
// the struct is the runtime truth; JSON is its storage: load reads it, save writes what differs from the defaults
//
//	const limen::property::Table& State::properties() {
//		using Self = State;
//		static const auto table = limen::property::table<Self>( "light", {
//			LIMEN_PROPERTY( power, "light.power", "how bright" ).min( 0 ),
//			LIMEN_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
//			LIMEN_PROPERTY( renderer.mode, "system.renderer.mode", "when its shadow map is drawn" ).among( { "in-range", "round robin", "once" } ),
//		} );
//		return table;
//	}
#if LIMEN_ENV_DREAMCAST
// no inspector on the dreamcast: descriptions are dropped
#define LIMEN_PROPERTY( member, name, ... ) limen::property::field<Self>( []( Self& self ) -> decltype(auto) { return ( self.member ); }, name )
#else
#define LIMEN_PROPERTY( member, ... ) limen::property::field<Self>( []( Self& self ) -> decltype(auto) { return ( self.member ); }, __VA_ARGS__ )
#endif

namespace limen {
	namespace property {
		enum class Kind : uint8_t { BOOL, INT, UINT, FLOAT, STRING, VECTOR, LIST, OTHER, ENTITY };
		// is given each file a value names, as written
		using Found = std::function<void( const limen::stl::string& )>;

		// how a C++ type is read from JSON, written to it, and compared. What it does are functions given the codec (a kind's implementation
		// reads its type's block, `ops`, from it: one function for every list, map or described struct); called through the members below
		struct Codec {
			Kind kind = Kind::OTHER;
			const char* type = ""; // what the inspector shows it as: "float", "vec3", "list<float>", ...
			bool (*reads)( const Codec&, void* field, const ext::json::Value& json ) = nullptr; // false: wrong json kind, field unchanged
			void (*writes)( const Codec&, const void* field, ext::json::Value& json ) = nullptr;
			bool (*equals)( const Codec&, const void* a, const void* b ) = nullptr;
			// a set's read, unlike a load's: null takes the fallback so get's output reads back as it was, unset values too; none: same as read
			bool (*assigns)( const Codec&, void* field, const void* fallback, const ext::json::Value& json ) = nullptr;
			// its bytes as a description stores them, see limen::property::bytes; unpack false: malformed
			void (*packs)( const Codec&, const void* field, limen::stl::writer& ) = nullptr;
			bool (*unpacks)( const Codec&, void* field, limen::stl::reader& ) = nullptr;
			// vectors only: component count, and copying the masked components over
			uint8_t components = 0;
			void (*merges)( const Codec&, void* field, const void* from, uint8_t mask ) = nullptr;
			// its JSON's structure as a hash (kinds, keys, lengths, nulls), which the inspector's rows of a list or object follow; none: always the same
			size_t (*shapes)( const Codec&, const void* field ) = nullptr;
			// each file it names: its strings, and a map's keys, as `files` (Property::Files) says; a struct's own file properties; none: names none
			void (*names)( const Codec&, const void* field, uint8_t files, const Found& ) = nullptr;
			// what its numbers are in memory, for a typed access with no JSON (a script's table): a number's (BOOL, INT, UINT, FLOAT) or a
			// vector's components' kind, `width` bytes each; none: OTHER
			Kind scalar = Kind::OTHER;
			uint8_t width = 0;
			const void* ops = nullptr; // a kind's: its type's block (kinds::List, Map, Object)
			// codecOf's: the hash of the type it packs (an enum's, its number's), the same in every library; a Windows DLL or a Dreamcast addon
			// has its own codecOf of each type, its functions and blocks at addresses of its own
			size_t id = 0;

			bool read( void* field, const ext::json::Value& json ) const { return reads( *this, field, json ); }
			void write( const void* field, ext::json::Value& json ) const { writes( *this, field, json ); }
			bool equal( const void* a, const void* b ) const { return equals( *this, a, b ); }
			bool assign( void* field, const void* fallback, const ext::json::Value& json ) const { return assigns( *this, field, fallback, json ); }
			void pack( const void* field, limen::stl::writer& w ) const { packs( *this, field, w ); }
			bool unpack( void* field, limen::stl::reader& r ) const { return unpacks( *this, field, r ); }
			void merge( void* field, const void* from, uint8_t mask ) const { merges( *this, field, from, mask ); }
			size_t shape( const void* field ) const { return shapes( *this, field ); }
			void files( const void* field, uint8_t which, const Found& found ) const { names( *this, field, which, found ); }
			// of the same type (its bytes the same): codecOf's of one type, from any library; else the same pack, and a kind's the same block
			bool sameType( const Codec& other ) const { return ( id != 0 && id == other.id ) || ( packs == other.packs && ops == other.ops ); }
		};
		template<typename T, typename = void> struct CodecOf; // specialized below for what can be a property
		template<typename T> const Codec& codecOf() {
			using Packed = typename std::conditional_t<std::is_enum_v<T>, std::underlying_type<T>, std::type_identity<T>>::type;
			static const Codec codec = []{ Codec c = CodecOf<T>::make(); c.id = (size_t) TYPE_HASH( Packed ); return c; }();
			return codec;
		}
		inline void emptyList( ext::json::Value& json ) { json = ext::json::Value::array(); } // [] when empty, not null
		// a set's read of a value copied whole: null takes the fallback
		template<typename T> bool assignWhole( const Codec& c, void* f, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return c.read( f, j );
			*(T*) f = *(const T*) fallback;
			return true;
		}

		// pack/unpack encoding: floats raw, aligned to their size up to 4 since the dreamcast reads values in place and faults on a misaligned read;
		// little-endian everywhere; integers, counts and lengths as varints, zigzag when signed so any width matches; strings and msgpack json length-prefixed
		namespace bytes {
			template<typename T> void put( limen::stl::writer& w, const T& v ) {
				if constexpr ( std::is_same_v<T, bool> ) w.u8( v ? 1 : 0 );
				else if constexpr ( std::is_enum_v<T> ) put( w, (std::underlying_type_t<T>) v );
				else if constexpr ( std::is_floating_point_v<T> ) { w.pad( sizeof( T ) < 4 ? sizeof( T ) : 4 ); w.bytes( &v, sizeof( T ) ); }
				else if constexpr ( std::is_signed_v<T> ) w.zigzag( (int64_t) v );
				else w.varint( (uint64_t) v );
			}
			template<typename T> bool get( limen::stl::reader& r, T& v ) {
				if constexpr ( std::is_same_v<T, bool> ) v = r.u8() != 0;
				else if constexpr ( std::is_enum_v<T> ) { std::underlying_type_t<T> u{}; get( r, u ); v = (T) u; }
				else if constexpr ( std::is_floating_point_v<T> ) { r.pad( sizeof( T ) < 4 ? sizeof( T ) : 4 ); r.bytes( &v, sizeof( T ) ); }
				else if constexpr ( std::is_signed_v<T> ) v = (T) r.zigzag();
				else v = (T) r.varint();
				return r.ok();
			}
			inline void put( limen::stl::writer& w, const limen::stl::string& v ) { w.string( v ); }
			inline bool get( limen::stl::reader& r, limen::stl::string& v ) { v = r.string(); return r.ok(); }
			void LIMEN_API put( limen::stl::writer&, const ext::json::Value& );
			bool LIMEN_API get( limen::stl::reader&, ext::json::Value& );
		}
		// codec pack/unpack through bytes::put/get
		template<typename T> void packed( const Codec&, const void* f, limen::stl::writer& w ) { bytes::put( w, *(const T*) f ); }
		template<typename T> bool unpacked( const Codec&, void* f, limen::stl::reader& r ) { return bytes::get( r, *(T*) f ); }

		// a named number: an enum stored as its value, like light.type point 1, spot 2, directional 4
		struct Name { const char* name; int64_t value; };

		struct LIMEN_API Property {
			limen::stl::string name; // its path, dotted: "light.power"
			limen::stl::vector<limen::stl::string> path; // { "light", "power" }
			limen::stl::string description;
			uint32_t changes = 0; // owner-defined bits of what a change rebuilds, see Binding::changed
			ext::json::Value values; // allowed values: [ ... ] one of, { "min", "max" } a range, null any
			limen::stl::vector<Name> names;
			limen::stl::vector<limen::stl::string> formerly; // older dotted names: read when its own is absent, erased on write
			const Codec* codec = nullptr;
			void* (*address)( void* object ) = nullptr; // the field of an object of its table's struct
			bool derived = false; // unset values come from its model, mesh or driver at build: not recorded
			// what in it names a file its entity reads, which an export packs: its strings (each of a list's, a map's values), a map's keys
			enum Files : uint8_t { STRINGS = 1, KEYS = 2 };
			uint8_t files = 0;
			// what finds the files a value names by its own rule: a description kept as JSON (a gui definition's images), a script's finder
			using FileFinder = std::function<void( const void* field, const Found& )>;
			FileFinder findFiles;

			Property() = default;
			Property( const char* name, const char* description );

			Property& effects( uint32_t bits ) { changes |= bits; return *this; }
			Property& derive() { derived = true; return *this; }
			Property& file( uint8_t which = STRINGS ) { files |= which; return *this; }
			Property& file( FileFinder finds ) { findFiles = std::move( finds ); return *this; }
			Property& min( double );
			Property& max( double );
			Property& range( double min, double max ) { return this->min( min ).max( max ); }
			Property& among( std::initializer_list<const char*> choices );
			Property& among( const ext::json::Value& choices ); // any json: true, false or "auto"
			Property& named( std::initializer_list<Name> );
			Property& was( const char* older ) { formerly.emplace_back( older ); return *this; }
			bool called( const limen::stl::string& ) const; // its name or a former one

			void* in( void* object ) const { return address( object ); }
			const void* in( const void* object ) const { return address( const_cast<void*>( object ) ); }
		};
		// each file a property's value names: its codec's by its Files, a JSON description's by its findFiles
		void LIMEN_API filesIn( const Property&, const void* field, const Found& );
		// a JSON value's as Files says: every string in it, its object's keys
		void LIMEN_API filesOf( const ext::json::Value&, uint8_t files, const Found& );

		struct LIMEN_API Table {
			limen::stl::string name;
			limen::stl::vector<Property> properties;
			const void* defaults = nullptr; // a default-constructed struct: what save omits
			// builds and destroys its struct in place to unpack property bytes into; zero for a table of no struct, a script's
			size_t size = 0, align = 0;
			void (*construct)( void* ) = nullptr;
			void (*destroy)( void* ) = nullptr;

			const Property* find( const limen::stl::string& name ) const;
		};

		// a struct field by its accessor; LIMEN_PROPERTY builds one from a member path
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
		void LIMEN_API packAll( const Table&, const void* object, limen::stl::writer& );
		bool LIMEN_API unpackAll( const Table&, void* object, limen::stl::reader& );

		// reads each property present in json, absent ones unchanged; `changed` gets each that differs
		void LIMEN_API load( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// writes what differs from the defaults at their paths and erases defaults, other keys untouched; `all` writes every one
		void LIMEN_API save( const Table&, const void* object, ext::json::Value& json, bool all = false );
		// load, but absent or invalid properties reset to their defaults
		void LIMEN_API reload( const Table&, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed = {} );
		// copies every property; `changed` gets each that differed
		void LIMEN_API copy( const Table&, void* into, const void* from, const std::function<void(const Property&)>& changed = {} );
		// the properties under a prefix, renamed relative to it: "light.power" under "light" is "power"
		Table LIMEN_API under( const Table&, const limen::stl::string& prefix, const limen::stl::string& name );
		// the properties renamed under a prefix, former names too: "power" under "light" is "light.power"
		Table LIMEN_API prefixed( const Table&, const limen::stl::string& prefix, const limen::stl::string& name );
		// erases a dotted path and any parent it leaves empty
		void LIMEN_API erase( ext::json::Value& json, const limen::stl::string& path );
		// one as json, named ones by name; null if the table has no such property
		ext::json::Value LIMEN_API get( const Table&, const void* object, const limen::stl::string& name );
		// "" or why it failed: unknown, wrong kind, not among its values, out of range; `which` gets the property set
		// null sets the default, so get's output round-trips for an undo, unset values too
		limen::stl::string LIMEN_API set( const Table&, void* object, const limen::stl::string& name, const ext::json::Value& value, const Property** which = nullptr );
		bool LIMEN_API isDefault( const Table&, const void* object, const Property& );
		// reads one as load does, named ones by name too; false: wrong kind, unchanged
		bool LIMEN_API read( const Property&, void* object, const ext::json::Value& );
		// one as json, as get returns it
		ext::json::Value LIMEN_API write( const Property&, const void* object );
		// its default as json; null when the table has no defaults
		ext::json::Value LIMEN_API fallback( const Table&, const Property& );

		// shorthands for a struct with `static const limen::property::Table& properties()`
		template<typename C> concept Described = requires { C::properties(); };
		template<Described C> void load( C& object, const ext::json::Value& json ) { load( C::properties(), &object, json ); }
		template<Described C> void save( const C& object, ext::json::Value& json, bool all = false ) { save( C::properties(), &object, json, all ); }
		template<Described C> ext::json::Value get( const C& object, const limen::stl::string& name ) { return get( C::properties(), &object, name ); }
		template<Described C> limen::stl::string set( C& object, const limen::stl::string& name, const ext::json::Value& value, const Property** which = nullptr ) { return set( C::properties(), &object, name, value, which ); }

		// a component's table on entities, see limen/engine/property/entity.h, and how a change is applied
		struct LIMEN_API Binding {
			const Table* table = nullptr;
			void* (*of)( limen::Entity& ) = nullptr; // the entity's component, or null
			void (*changed)( limen::Entity&, const Property& ) = nullptr;
			// rewrites an older file's keys, rooted at `system`, into the table's form, once as the description is built;
			// only keys the file itself has: a prefab's come from its own file
			void (*upgrade)( ext::json::Value& ) = nullptr;
			bool recorded = true; // false: left out of an entity's record, like a graph description derived from its model
		};
		void LIMEN_API bind( const Binding& );
		bool LIMEN_API unbind( const Table* ); // removes the binding for that table
		// bound tables, in bind order
		const limen::stl::vector<Binding>& LIMEN_API bindings();
		// counts each bind and unbind: what is worked out of the bound tables is stale once it moves (a module's closing takes its tables out)
		size_t LIMEN_API bindingsRevision();
		struct Bound { const Binding* binding = nullptr; void* object = nullptr; const Property* property = nullptr; };
		// the tables of an entity's components
		limen::stl::vector<Bound> LIMEN_API of( limen::Entity& );
		// the named property on an entity; binding null if none
		Bound LIMEN_API find( limen::Entity&, const limen::stl::string& name );
		ext::json::Value LIMEN_API get( limen::Entity&, const limen::stl::string& name );
		// "" or why it failed; the component's `changed` applies it
		limen::stl::string LIMEN_API set( limen::Entity&, const limen::stl::string& name, const ext::json::Value& value );
		// as codec bytes: pack false when absent, unpack sets from them
		bool LIMEN_API pack( limen::Entity&, const limen::stl::string& name, limen::stl::vector<uint8_t>& );
		limen::stl::string LIMEN_API unpack( limen::Entity&, const limen::stl::string& name, const limen::stl::vector<uint8_t>& );
		// typed get: false if it has none of that name and type
		template<typename T> bool get( limen::Entity& entity, const limen::stl::string& name, T& out ) {
			const auto bound = find( entity, name );
			const auto& codec = codecOf<T>();
			if ( !bound.property ) return false;
			if ( bound.property->codec == &codec ) { out = *(const T*) bound.property->in( bound.object ); return true; }
			// same type from another library's codec
			if ( bound.property->codec->kind != codec.kind || std::strcmp( bound.property->codec->type, codec.type ) != 0 ) return false;
			limen::stl::vector<uint8_t> bytes;
			limen::stl::writer w( bytes );
			bound.property->codec->pack( bound.property->in( bound.object ), w );
			limen::stl::reader r( bytes.data(), bytes.size() );
			return codec.unpack( &out, r );
		}

		// an unset number is a NaN, like a body's gravity deferring to the world's (limen::math::isNaN: by its bits, as -ffast-math folds std::isnan)
		template<typename T> bool isUnset( const T& x ) {
			if constexpr ( std::is_same_v<T, float> || std::is_same_v<T, double> ) return limen::math::isNaN( x );
			else return false;
		}

		// structure hashes, Codec::shape's: a JSON's kind, an object's keys and members, a list's length and first 64 members
		namespace shape {
			enum : size_t { OBJECT = 1, LIST = 2, BOOL = 3, INTEGER = 4, FLOAT = 5, STRING = 6, NONE = 7 };
			size_t LIMEN_API of( const ext::json::Value& );
			inline size_t of( const Codec& codec, const void* field ) { return codec.shapes ? codec.shape( field ) : 0; }
			template<typename T> size_t number( const T& v ) { return isUnset( v ) ? NONE : std::is_floating_point_v<T> ? FLOAT : INTEGER; }
			// a list of `count` members, the first 64 by `member`
			template<typename F> size_t list( size_t count, F&& member ) { size_t seed = LIST; limen::hash( seed, count ); for ( size_t i = 0; i < count && i < 64; ++i ) limen::hash( seed, member( i ) ); return seed; }
		}

		// a list's, a map's and a described struct's codec is one implementation of its kind (property.cpp) over what its type gives: an ops
		// block of a few small functions, its element's codec called through as it is used (a type holding a list of itself does not recurse at
		// its codec's making). A type's own code is that block and the codec's calls into its kind, not every operation written again for it
		namespace kinds {
			// a temporary of a type: made in place, moved and copied into the field, destroyed
			struct Type {
				size_t size = 0, align = 0;
				void (*construct)( void* at ) = nullptr;
				void (*destroy)( void* at ) = nullptr;
				void (*move)( void* to, void* from ) = nullptr;
				void (*copy)( void* to, const void* from ) = nullptr;
			};
			template<typename T> constexpr Type typeOf() {
				return { sizeof( T ), alignof( T ), []( void* at ) { ::new ( at ) T(); }, []( void* at ) { ( (T*) at )->~T(); },
					[]( void* to, void* from ) { *(T*) to = std::move( *(T*) from ); }, []( void* to, const void* from ) { *(T*) to = *(const T*) from; } };
			}
			struct List {
				Type type;
				const Codec& (*element)() = nullptr;
				size_t (*size)( const void* list ) = nullptr;
				void* (*at)( const void* list, size_t i ) = nullptr;
				void (*resize)( void* list, size_t n ) = nullptr;
			};
			struct Map {
				using Visit = void (*)( void* context, const limen::stl::string& key, const void* value );
				Type type;
				const Codec& (*element)() = nullptr;
				size_t (*size)( const void* map ) = nullptr;
				void* (*emplace)( void* map, const limen::stl::string& key ) = nullptr; // its value at the key, made if not there
				const void* (*find)( const void* map, const limen::stl::string& key ) = nullptr; // null: not there
				void (*each)( const void* map, Visit, void* context ) = nullptr;
			};
			struct Object {
				const Table& (*table)() = nullptr;
				void (*copy)( void* to, const void* from ) = nullptr;
			};
			// a codec of a kind: its operations the kind's (property.cpp), its ops the type's block
			Codec LIMEN_API codecOf( const List& );
			Codec LIMEN_API codecOf( const Map& );
			Codec LIMEN_API codecOf( const Object& );
		}

		// the codecs
		template<> struct CodecOf<bool> {
			static Codec make() { Codec c = { Kind::BOOL, "bool",
				[]( const Codec&, void* f, const ext::json::Value& j ) { if ( !j.is_boolean() && !j.is_number() ) return false; *(bool*) f = j.is_boolean() ? j.get<bool>() : j.get<double>() != 0; return true; },
				[]( const Codec&, const void* f, ext::json::Value& j ) { j = *(const bool*) f; },
				[]( const Codec&, const void* a, const void* b ) { return *(const bool*) a == *(const bool*) b; }, &assignWhole<bool>, &packed<bool>, &unpacked<bool> };
				c.shapes = []( const Codec&, const void* ) -> size_t { return shape::BOOL; };
				c.scalar = Kind::BOOL;
				c.width = sizeof( bool );
				return c; }
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>>> {
			static Codec make() {
				constexpr Kind kind = std::is_floating_point_v<T> ? Kind::FLOAT : std::is_signed_v<T> ? Kind::INT : Kind::UINT;
				Codec c = { kind, std::is_floating_point_v<T> ? "float" : std::is_signed_v<T> ? "int" : "uint",
					[]( const Codec&, void* f, const ext::json::Value& j ) { if ( !j.is_number() && !j.is_boolean() ) return false; *(T*) f = j.is_boolean() ? (T) j.get<bool>() : std::is_floating_point_v<T> ? (T) j.get<double>() : j.is_number_float() ? (T) j.get<double>() : std::is_signed_v<T> ? (T) j.get<int64_t>() : (T) j.get<uint64_t>(); return true; },
					[]( const Codec&, const void* f, ext::json::Value& j ) { if ( isUnset( *(const T*) f ) ) j = ext::json::Value(); else j = *(const T*) f; }, // unset: null
					[]( const Codec&, const void* a, const void* b ) { return *(const T*) a == *(const T*) b || ( isUnset( *(const T*) a ) && isUnset( *(const T*) b ) ); }, &assignWhole<T>, &packed<T>, &unpacked<T> }; // NaNs compared by bits
				c.shapes = []( const Codec&, const void* f ) { return shape::number( *(const T*) f ); };
				c.scalar = kind;
				c.width = sizeof( T );
				return c;
			}
		};
		template<typename T> struct CodecOf<T, std::enable_if_t<std::is_enum_v<T>>> {
			using U = std::underlying_type_t<T>;
			static Codec make() { Codec c = CodecOf<U>::make(); return c; } // an enum as its underlying number
		};
		template<> struct CodecOf<limen::stl::string> {
			static Codec make() { Codec c = { Kind::STRING, "string",
				[]( const Codec&, void* f, const ext::json::Value& j ) { if ( !j.is_string() ) return false; *(limen::stl::string*) f = j.get<limen::stl::string>(); return true; },
				[]( const Codec&, const void* f, ext::json::Value& j ) { j = *(const limen::stl::string*) f; },
				[]( const Codec&, const void* a, const void* b ) { return *(const limen::stl::string*) a == *(const limen::stl::string*) b; }, &assignWhole<limen::stl::string>, &packed<limen::stl::string>, &unpacked<limen::stl::string> };
				c.shapes = []( const Codec&, const void* ) -> size_t { return shape::STRING; };
				c.names = []( const Codec&, const void* f, uint8_t files, const Found& found ) { if ( files & Property::STRINGS ) found( *(const limen::stl::string*) f ); };
				return c; }
		};
		template<typename T, size_t N> struct CodecOf<pod::Vector<T,N>> {
			static Codec make() {
				static const char* types[] = { "vec0", "vec1", "vec2", "vec3", "vec4" };
				Codec codec = { Kind::VECTOR, N <= 4 ? types[N] : "vec",
					[]( const Codec&, void* f, const ext::json::Value& j ) { // fewer elements keep the rest, a 3-element ambient sets an RGBA's colour; null keeps one, like a camera's limits [ null, -1, null ]
						if ( !j.is_array() || j.empty() ) return false;
						const size_t n = std::min<size_t>( N, j.size() );
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_number() && !j[i].is_boolean() && !j[i].is_null() ) return false;
						auto& v = *(pod::Vector<T,N>*) f;
						for ( size_t i = 0; i < n; ++i ) if ( !j[i].is_null() ) v[i] = j[i].is_boolean() ? (T) j[i].template get<bool>() : (T) j[i].template get<double>();
						return true;
					},
					// unset components are written null and compare equal
					[]( const Codec&, const void* f, ext::json::Value& j ) { const auto& v = *(const pod::Vector<T,N>*) f; emptyList( j ); for ( size_t i = 0; i < N; ++i ) { if ( isUnset( v[i] ) ) j.emplace_back(); else j.emplace_back( v[i] ); } },
					[]( const Codec&, const void* a, const void* b ) { const auto& x = *(const pod::Vector<T,N>*) a; const auto& y = *(const pod::Vector<T,N>*) b; for ( size_t i = 0; i < N; ++i ) if ( !( x[i] == y[i] ) && !( isUnset( x[i] ) && isUnset( y[i] ) ) ) return false; return true; },
					// null takes the fallback: a gravity of [ null, null, null ] is the world's again
					[]( const Codec& c, void* f, const void* fallback, const ext::json::Value& j ) {
						if ( j.is_null() ) { *(pod::Vector<T,N>*) f = *(const pod::Vector<T,N>*) fallback; return true; }
						if ( !c.read( f, j ) ) return false;
						for ( size_t i = 0; i < std::min<size_t>( N, j.size() ); ++i ) if ( j[i].is_null() ) ( *(pod::Vector<T,N>*) f )[i] = ( *(const pod::Vector<T,N>*) fallback )[i];
						return true;
					},
					[]( const Codec&, const void* f, limen::stl::writer& w ) { const auto& v = *(const pod::Vector<T,N>*) f; for ( size_t i = 0; i < N; ++i ) bytes::put( w, v[i] ); },
					[]( const Codec&, void* f, limen::stl::reader& r ) { auto& v = *(pod::Vector<T,N>*) f; for ( size_t i = 0; i < N; ++i ) bytes::get( r, v[i] ); return r.ok(); } };
				codec.components = (uint8_t) std::min<size_t>( N, 8 );
				codec.merges = []( const Codec&, void* f, const void* from, uint8_t mask ) { auto& v = *(pod::Vector<T,N>*) f; const auto& o = *(const pod::Vector<T,N>*) from; for ( size_t i = 0; i < N && i < 8; ++i ) if ( mask & ( 1u << i ) ) v[i] = o[i]; };
				codec.shapes = []( const Codec&, const void* f ) { const auto& v = *(const pod::Vector<T,N>*) f; return shape::list( N, [&]( size_t i ) { return shape::number( v[i] ); } ); };
				if constexpr ( std::is_arithmetic_v<T> ) {
					codec.scalar = codecOf<T>().scalar;
					codec.width = sizeof( T );
				}
				return codec;
			}
		};
		// true, false, or "auto" to leave it to its user
		enum class Toggle : uint8_t { OFF, ON, AUTO };
		template<> struct CodecOf<Toggle> {
			static Codec make() { Codec c = { Kind::OTHER, "bool or auto",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<limen::stl::string>() != "auto" ) return false; *(Toggle*) f = Toggle::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(Toggle*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? Toggle::ON : Toggle::OFF;
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { const Toggle v = *(const Toggle*) f; if ( v == Toggle::AUTO ) j = "auto"; else j = v == Toggle::ON; },
				[]( const Codec&, const void* a, const void* b ) { return *(const Toggle*) a == *(const Toggle*) b; }, &assignWhole<Toggle>, &packed<Toggle>, &unpacked<Toggle> };
				c.shapes = []( const Codec&, const void* f ) -> size_t { return *(const Toggle*) f == Toggle::AUTO ? shape::STRING : shape::BOOL; };
				return c; }
		};
		// an entity by its uid (the authority; the pointer a cache that dangles once nothing has it): the uid as JSON, null none; a script's its Object
		template<> struct CodecOf<pod::Resolvable<limen::Entity>> {
			using Entity = pod::Resolvable<limen::Entity>;
			static Codec make() { Codec c = { Kind::ENTITY, "entity",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( !j.is_null() && !j.is_number() ) return false;
					*(Entity*) f = Entity{ j.is_null() ? 0 : j.is_number_float() ? (size_t) j.get<double>() : (size_t) j.get<uint64_t>(), nullptr };
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { const size_t uid = ( (const Entity*) f )->uid; if ( uid ) j = (uint64_t) uid; else j = ext::json::Value(); },
				[]( const Codec&, const void* a, const void* b ) { return ( (const Entity*) a )->uid == ( (const Entity*) b )->uid; }, &assignWhole<Entity>,
				[]( const Codec&, const void* f, limen::stl::writer& w ) { w.varint( ( (const Entity*) f )->uid ); },
				[]( const Codec&, void* f, limen::stl::reader& r ) { *(Entity*) f = Entity{ (size_t) r.varint(), nullptr }; return r.ok(); } };
				c.shapes = []( const Codec&, const void* f ) -> size_t { return ( (const Entity*) f )->uid ? shape::INTEGER : shape::NONE; };
				return c; }
		};
		// raw json for what is a description rather than a value, like a post stack: stored verbatim
		template<> struct CodecOf<ext::json::Value> {
			static Codec make() { Codec c = { Kind::OTHER, "json",
				[]( const Codec&, void* f, const ext::json::Value& j ) { *(ext::json::Value*) f = j; return true; },
				[]( const Codec&, const void* f, ext::json::Value& j ) { j = *(const ext::json::Value*) f; },
				[]( const Codec&, const void* a, const void* b ) { return *(const ext::json::Value*) a == *(const ext::json::Value*) b; },
				nullptr, &packed<ext::json::Value>, &unpacked<ext::json::Value> };
				c.shapes = []( const Codec&, const void* f ) { return shape::of( *(const ext::json::Value*) f ); };
				c.names = []( const Codec&, const void* f, uint8_t files, const Found& found ) { filesOf( *(const ext::json::Value*) f, files, found ); };
				return c; }
		};
		// lists: a C array needs every element, a vector takes any length
		template<typename T, size_t N> struct CodecOf<T[N]> {
			static Codec make() { Codec c = { Kind::LIST, "list",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( !j.is_array() || j.size() != N ) return false;
					T read[N]; for ( size_t i = 0; i < N; ++i ) { read[i] = ( (T*) f )[i]; if ( !codecOf<T>().read( &read[i], j[i] ) ) return false; }
					for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = read[i];
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { emptyList( j ); for ( size_t i = 0; i < N; ++i ) codecOf<T>().write( &( (const T*) f )[i], j.emplace_back() ); },
				[]( const Codec&, const void* a, const void* b ) { for ( size_t i = 0; i < N; ++i ) if ( !codecOf<T>().equal( &( (const T*) a )[i], &( (const T*) b )[i] ) ) return false; return true; },
				[]( const Codec& c, void* f, const void* fallback, const ext::json::Value& j ) { if ( !j.is_null() ) return c.read( f, j ); for ( size_t i = 0; i < N; ++i ) ( (T*) f )[i] = ( (const T*) fallback )[i]; return true; },
				[]( const Codec&, const void* f, limen::stl::writer& w ) { for ( size_t i = 0; i < N; ++i ) codecOf<T>().pack( &( (const T*) f )[i], w ); },
				[]( const Codec&, void* f, limen::stl::reader& r ) { for ( size_t i = 0; i < N; ++i ) if ( !codecOf<T>().unpack( &( (T*) f )[i], r ) ) return false; return true; } };
				c.shapes = []( const Codec&, const void* f ) { return shape::list( N, [&]( size_t i ) { return shape::of( codecOf<T>(), &( (const T*) f )[i] ); } ); };
				c.names = []( const Codec&, const void* f, uint8_t files, const Found& found ) { const auto& of = codecOf<T>(); if ( of.names ) for ( size_t i = 0; i < N; ++i ) of.files( &( (const T*) f )[i], files, found ); };
				return c; }
		};
		template<typename T> const kinds::List& listOf() {
			using L = limen::stl::vector<T>;
			static constexpr kinds::List ops = { kinds::typeOf<L>(), &codecOf<T>,
				[]( const void* l ) { return ( (const L*) l )->size(); },
				[]( const void* l, size_t i ) -> void* { return (void*) &( *(const L*) l )[i]; },
				[]( void* l, size_t n ) { ( (L*) l )->resize( n ); } };
			return ops;
		}
		template<typename T> struct CodecOf<limen::stl::vector<T>> {
			static Codec make() { return kinds::codecOf( listOf<T>() ); }
		};
		// a pair as a two-element list
		template<typename A, typename B> struct CodecOf<std::pair<A, B>> {
			using Pair = std::pair<A, B>;
			static Codec make() { Codec c = { Kind::LIST, "pair",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( !j.is_array() || j.size() != 2 ) return false;
					Pair read = *(const Pair*) f;
					if ( !codecOf<A>().read( &read.first, j[0] ) || !codecOf<B>().read( &read.second, j[1] ) ) return false;
					*(Pair*) f = std::move( read );
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { const auto& p = *(const Pair*) f; emptyList( j ); codecOf<A>().write( &p.first, j.emplace_back() ); codecOf<B>().write( &p.second, j.emplace_back() ); },
				[]( const Codec&, const void* a, const void* b ) { const auto& x = *(const Pair*) a; const auto& y = *(const Pair*) b; return codecOf<A>().equal( &x.first, &y.first ) && codecOf<B>().equal( &x.second, &y.second ); }, &assignWhole<Pair>,
				[]( const Codec&, const void* f, limen::stl::writer& w ) { const auto& p = *(const Pair*) f; codecOf<A>().pack( &p.first, w ); codecOf<B>().pack( &p.second, w ); },
				[]( const Codec&, void* f, limen::stl::reader& r ) { auto& p = *(Pair*) f; return codecOf<A>().unpack( &p.first, r ) && codecOf<B>().unpack( &p.second, r ); } };
				c.shapes = []( const Codec&, const void* f ) { const auto& p = *(const Pair*) f; return shape::list( 2, [&]( size_t i ) { return i == 0 ? shape::of( codecOf<A>(), &p.first ) : shape::of( codecOf<B>(), &p.second ); } ); };
				c.names = []( const Codec&, const void* f, uint8_t files, const Found& found ) {
					const auto& p = *(const Pair*) f;
					if ( const auto& of = codecOf<A>(); of.names ) of.files( &p.first, files, found );
					if ( const auto& of = codecOf<B>(); of.names ) of.files( &p.second, files, found );
				};
				return c; }
		};
		// optional: its value or null; packed as a flag byte, then the value
		template<typename T> struct CodecOf<std::optional<T>> {
			using Optional = std::optional<T>;
			static Codec make() { Codec c = { Kind::OTHER, "optional",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( j.is_null() ) { ( (Optional*) f )->reset(); return true; }
					T read = *(const Optional*) f ? **(const Optional*) f : T{};
					if ( !codecOf<T>().read( &read, j ) ) return false;
					*(Optional*) f = std::move( read );
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { const auto& o = *(const Optional*) f; if ( o ) codecOf<T>().write( &*o, j ); else j = ext::json::Value(); },
				[]( const Codec&, const void* a, const void* b ) { const auto& x = *(const Optional*) a; const auto& y = *(const Optional*) b; return x.has_value() == y.has_value() && ( !x || codecOf<T>().equal( &*x, &*y ) ); }, &assignWhole<Optional>,
				[]( const Codec&, const void* f, limen::stl::writer& w ) { const auto& o = *(const Optional*) f; w.u8( o ? 1 : 0 ); if ( o ) codecOf<T>().pack( &*o, w ); },
				[]( const Codec&, void* f, limen::stl::reader& r ) {
					auto& o = *(Optional*) f;
					if ( !r.u8() ) { o.reset(); return r.ok(); }
					T read{};
					if ( !codecOf<T>().unpack( &read, r ) ) return false;
					o = std::move( read );
					return true;
				} };
				c.shapes = []( const Codec&, const void* f ) { const auto& o = *(const Optional*) f; return o ? shape::of( codecOf<T>(), &*o ) : (size_t) shape::NONE; };
				c.names = []( const Codec&, const void* f, uint8_t files, const Found& found ) { const auto& o = *(const Optional*) f; if ( const auto& of = codecOf<T>(); of.names && o ) of.files( &*o, files, found ); };
				return c; }
		};
		// string-keyed maps as json objects; packed in key order so an unordered map's bytes do not depend on its filling
		template<typename M> const kinds::Map& mapOf() {
			static constexpr kinds::Map ops = { kinds::typeOf<M>(), &codecOf<typename M::mapped_type>,
				[]( const void* m ) { return ( (const M*) m )->size(); },
				[]( void* m, const limen::stl::string& key ) -> void* { return &( *(M*) m )[key]; },
				[]( const void* m, const limen::stl::string& key ) -> const void* { const auto& map = *(const M*) m; const auto it = map.find( key ); return it == map.end() ? nullptr : &it->second; },
				[]( const void* m, kinds::Map::Visit visit, void* context ) { for ( const auto& [ key, value ] : *(const M*) m ) visit( context, key, &value ); } };
			return ops;
		}
		template<typename M> struct MapCodec {
			static Codec make() { return kinds::codecOf( mapOf<M>() ); }
		};
		template<typename T> struct CodecOf<limen::stl::map<limen::stl::string, T>> : MapCodec<limen::stl::map<limen::stl::string, T>> {};
		template<typename T> struct CodecOf<limen::stl::unordered_map<limen::stl::string, T>> : MapCodec<limen::stl::unordered_map<limen::stl::string, T>> {};
		// a struct with its own table as a json object, absent properties unchanged: a body's media
		template<typename T> const kinds::Object& objectOf() {
			static constexpr kinds::Object ops = { &T::properties, []( void* to, const void* from ) { *(T*) to = *(const T*) from; } };
			return ops;
		}
		template<typename T> struct CodecOf<T, std::enable_if_t<Described<T>>> {
			static Codec make() { return kinds::codecOf( objectOf<T>() ); }
		};
	}
}
