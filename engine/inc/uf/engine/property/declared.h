#pragma once

#include <uf/engine/property/property.h>
#include <uf/utils/memory/deque.h>

#include <algorithm>

// a table declared at runtime rather than by a struct, a script's ent:properties: each value typed in its own slot, no JSON, in table order
// an entity's are a Values in its Declarations component; of, find, get and set treat them as any other table
namespace uf {
	namespace property {
		// a declared property's storage type; ENTITY an entity (a script's Object, a record's persistent ID)
		enum class Type : uint8_t { BOOL, INT, FLOAT, STRING, VEC2, VEC3, VEC4, NUMBERS, STRINGS, JSON, ENTITY };

		// declared with no default: unset until set, null as JSON
		template<typename T> struct Optional { T value{}; bool set = false; };

		namespace impl {
			template<typename... T> constexpr size_t largest() { size_t n = 0; ( ( n = std::max( n, std::max( sizeof( T ), sizeof( Optional<T> ) ) ) ), ... ); return n; }
			template<typename... T> constexpr size_t strictest() { size_t n = 1; ( ( n = std::max( n, std::max( alignof( T ), alignof( Optional<T> ) ) ) ), ... ); return n; }
			#define UF_PROPERTY_SLOT_TYPES bool, int64_t, double, uf::stl::string, pod::Vector2f, pod::Vector3f, pod::Vector4f, uf::stl::vector<double>, uf::stl::vector<uf::stl::string>, ext::json::Value, pod::Resolvable<uf::Entity>
			inline constexpr size_t SLOT = largest<UF_PROPERTY_SLOT_TYPES>(), SLOT_ALIGN = strictest<UF_PROPERTY_SLOT_TYPES>();
			#undef UF_PROPERTY_SLOT_TYPES
		}
		// room for a value of any of them
		struct Slot { alignas( impl::SLOT_ALIGN ) unsigned char bytes[impl::SLOT]; };
		inline constexpr size_t SLOTS = 64; // the most a declared table has

		struct Declared;
		// an entity's values of a declared table, and its script's change callback
		struct UF_API Values {
			const Declared* declared = nullptr;
			uf::stl::vector<Slot> slots;
			std::function<void( uf::Entity&, const Values&, const Property& )> changed;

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

		struct UF_API Declared {
			Table table; // its name is its prefix: "door" of door.speed
			Binding binding;
			uf::stl::vector<Type> types; // each property's
			uf::stl::vector<uint8_t> optional; // no default: unset until set
			uf::stl::vector<ext::json::Value> fallbacks; // each one's default as declared
			Values defaults; // built by declare
			uf::stl::deque<uf::stl::string> strings; // storage for named values' names

			// one more, in the next slot; none past SLOTS
			Property& add( const uf::stl::string& name, const uf::stl::string& description, Type, bool optional, const ext::json::Value& fallback );
			// a named value's name, alive as long as the table
			const char* intern( const uf::stl::string& );
			size_t indexOf( const Property& property ) const { return &property - table.properties.data(); }
			bool has( const Property& property ) const { return !table.properties.empty() && &property >= table.properties.data() && &property < table.properties.data() + table.properties.size(); }
		};

		// interned for good under a key, a script's file and table name: a later declare of the key returns the first; `why`: a default of the wrong kind
		const Declared* UF_API declare( const uf::stl::string& key, Declared&&, uf::stl::string* why = nullptr );
		const Declared* UF_API declared( const uf::stl::string& key );

		// an entity's values of declared tables
		struct UF_API Declarations {
			uf::stl::vector<Values> tables;
			Values* find( const Declared& );
			Values* find( const uf::stl::string& name ); // by its table's name
		};
		Declarations* UF_API declarationsOf( uf::Entity& );
		// an entity's values of one, built on first use: defaults, then its description's unclaimed keys, former names too
		Values& UF_API attach( uf::Entity&, const Declared& );
	}
}
