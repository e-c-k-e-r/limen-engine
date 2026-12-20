#pragma once

#include <uf/engine/property/property.h>
#include <uf/utils/memory/deque.h>

#include <algorithm>

// a table said while running, not by a struct (a script's: ent:properties): each property's value kept typed in a slot of its own (no JSON), the slots in
// the table's order. An entity's are a Values, in its Declarations (a component); of, find, get and set see them as any other table's
namespace uf {
	namespace property {
		// what a declared property is kept as
		enum class Type : uint8_t { BOOL, INT, FLOAT, STRING, VEC2, VEC3, VEC4, NUMBERS, STRINGS, JSON };

		// one declared with no default: unset until set (a null as JSON)
		template<typename T> struct Optional { T value{}; bool set = false; };

		namespace impl {
			template<typename... T> constexpr size_t largest() { size_t n = 0; ( ( n = std::max( n, std::max( sizeof( T ), sizeof( Optional<T> ) ) ) ), ... ); return n; }
			template<typename... T> constexpr size_t strictest() { size_t n = 1; ( ( n = std::max( n, std::max( alignof( T ), alignof( Optional<T> ) ) ) ), ... ); return n; }
			#define UF_PROPERTY_KEPT bool, int64_t, double, uf::stl::string, pod::Vector2f, pod::Vector3f, pod::Vector4f, uf::stl::vector<double>, uf::stl::vector<uf::stl::string>, ext::json::Value
			inline constexpr size_t SLOT = largest<UF_PROPERTY_KEPT>(), SLOT_ALIGN = strictest<UF_PROPERTY_KEPT>();
			#undef UF_PROPERTY_KEPT
		}
		// room for a value of any of them
		struct Slot { alignas( impl::SLOT_ALIGN ) unsigned char bytes[impl::SLOT]; };
		inline constexpr size_t SLOTS = 64; // the most a declared table has

		struct Declared;
		// an entity's values of a declared table, and what it is told of a change of one (its script's)
		struct UF_API Values {
			const Declared* declared = nullptr;
			uf::stl::vector<Slot> slots;
			std::function<void( uf::Entity&, const Values&, const Property& )> changed;

			Values() = default;
			explicit Values( const Declared&, const Values* from = nullptr ); // its defaults (or another's)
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
			uf::stl::vector<uint8_t> optional; // (no default: nothing until said)
			uf::stl::vector<ext::json::Value> fallbacks; // each one's default as declared
			Values defaults; // made by declare
			uf::stl::deque<uf::stl::string> strings; // what a named one's names point at

			// one more, in the next slot (none past SLOTS)
			Property& add( const uf::stl::string& name, const uf::stl::string& description, Type, bool optional, const ext::json::Value& fallback );
			// a name kept as long as it is (a named one's)
			const char* intern( const uf::stl::string& );
			size_t indexOf( const Property& property ) const { return &property - table.properties.data(); }
			bool has( const Property& property ) const { return !table.properties.empty() && &property >= table.properties.data() && &property < table.properties.data() + table.properties.size(); }
		};

		// kept for good under a key (a script's file and its table's name), made the first time: a later one of the same key is that one; "" or why not
		// (a default that is not one of its kind)
		const Declared* UF_API declare( const uf::stl::string& key, Declared&&, uf::stl::string* why = nullptr );
		const Declared* UF_API declared( const uf::stl::string& key );

		// an entity's values of declared tables
		struct UF_API Declarations {
			uf::stl::vector<Values> tables;
			Values* find( const Declared& );
			Values* find( const uf::stl::string& name ); // by its table's name
		};
		Declarations* UF_API declarationsOf( uf::Entity& );
		// an entity's values of one: made the first time (its defaults, then what its description says that nothing else claims, its older names too)
		Values& UF_API attach( uf::Entity&, const Declared& );
	}
}
