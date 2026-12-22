#pragma once

#include <limen/engine/property/property.h>
#include <limen/utils/memory/deque.h>

#include <algorithm>

// a table declared at runtime rather than by a struct, a script's ent:properties: each value typed in its own slot, no JSON, in table order
// an entity's are a Values in its Declarations component; of, find, get and set treat them as any other table
namespace limen {
	namespace property {
		// a declared property's storage type; ENTITY an entity (a script's Object, a record's persistent ID)
		enum class Type : uint8_t { BOOL, INT, FLOAT, STRING, VEC2, VEC3, VEC4, NUMBERS, STRINGS, JSON, ENTITY };

		// declared with no default: unset until set, null as JSON
		template<typename T> struct Optional { T value{}; bool set = false; };

		namespace impl {
			template<typename... T> constexpr size_t largest() { size_t n = 0; ( ( n = std::max( n, std::max( sizeof( T ), sizeof( Optional<T> ) ) ) ), ... ); return n; }
			template<typename... T> constexpr size_t strictest() { size_t n = 1; ( ( n = std::max( n, std::max( alignof( T ), alignof( Optional<T> ) ) ) ), ... ); return n; }
			#define LIMEN_PROPERTY_SLOT_TYPES bool, int64_t, double, limen::stl::string, pod::Vector2f, pod::Vector3f, pod::Vector4f, limen::stl::vector<double>, limen::stl::vector<limen::stl::string>, ext::json::Value, pod::Resolvable<limen::Entity>
			inline constexpr size_t SLOT = largest<LIMEN_PROPERTY_SLOT_TYPES>(), SLOT_ALIGN = strictest<LIMEN_PROPERTY_SLOT_TYPES>();
			#undef LIMEN_PROPERTY_SLOT_TYPES
		}
		// room for a value of any of them
		struct Slot { alignas( impl::SLOT_ALIGN ) unsigned char bytes[impl::SLOT]; };
		inline constexpr size_t SLOTS = 64; // the most a declared table has

		struct Declared;
		// an entity's values of a declared table, and its script's change callback
		struct LIMEN_API Values {
			const Declared* declared = nullptr;
			limen::stl::vector<Slot> slots;
			std::function<void( limen::Entity&, const Values&, const Property& )> changed;

			Values() = default;
			explicit Values( const Declared&, const Values* from = nullptr ); // its defaults, or a copy of `from`
			Values( const Values& );
			Values( Values&& ) noexcept;
			Values& operator=( const Values& );
			Values& operator=( Values&& ) noexcept;
			~Values();

			void* object() { return slots.data(); }
			const void* object() const { return slots.data(); }
		};

		struct LIMEN_API Declared {
			Table table; // its name is its prefix: "door" of door.speed
			Binding binding;
			limen::stl::vector<Type> types; // each property's
			limen::stl::vector<uint8_t> optional; // no default: unset until set
			limen::stl::vector<ext::json::Value> fallbacks; // each one's default as declared
			Values defaults; // built by declare
			limen::stl::deque<limen::stl::string> strings; // storage for named values' names

			// one more, in the next slot; none past SLOTS
			Property& add( const limen::stl::string& name, const limen::stl::string& description, Type, bool optional, const ext::json::Value& fallback );
			// a named value's name, alive as long as the table
			const char* intern( const limen::stl::string& );
			size_t indexOf( const Property& property ) const { return &property - table.properties.data(); }
			bool has( const Property& property ) const { return !table.properties.empty() && &property >= table.properties.data() && &property < table.properties.data() + table.properties.size(); }
		};

		// interned for good under a key, a script's file and table name: a later declare of the key returns the first; `why`: a default of the wrong kind
		const Declared* LIMEN_API declare( const limen::stl::string& key, Declared&&, limen::stl::string* why = nullptr );
		const Declared* LIMEN_API declared( const limen::stl::string& key );

		// an entity's values of declared tables
		struct LIMEN_API Declarations {
			limen::stl::vector<Values> tables;
			Values* find( const Declared& );
			Values* find( const limen::stl::string& name ); // by its table's name
		};
		Declarations* LIMEN_API declarationsOf( limen::Entity& );
		// an entity's values of one, built on first use: defaults, then its description's unclaimed keys, former names too
		Values& LIMEN_API attach( limen::Entity&, const Declared& );
	}
}
