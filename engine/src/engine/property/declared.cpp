#include <uf/engine/property/declared.h>
#include <uf/engine/object/object.h>
#include <uf/engine/description/description.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/memory/unordered_map.h>

#include <array>
#include <mutex>
#include <new>

namespace uf {
	namespace property {
		// one that may be nothing: its value's codec, a null where it is not said (a set's null is its fallback's, nothing when that is)
		template<typename T> struct CodecOf<Optional<T>> {
			static Codec make() { return { codecOf<T>().kind, codecOf<T>().type,
				[]( void* f, const ext::json::Value& j ) {
					auto& o = *(Optional<T>*) f;
					if ( j.is_null() ) { o.set = false; return true; }
					if ( !codecOf<T>().read( &o.value, j ) ) return false;
					o.set = true;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const auto& o = *(const Optional<T>*) f; if ( o.set ) codecOf<T>().write( &o.value, j ); else j = ext::json::Value(); },
				[]( const void* a, const void* b ) { const auto& x = *(const Optional<T>*) a; const auto& y = *(const Optional<T>*) b; return x.set == y.set && ( !x.set || codecOf<T>().equal( &x.value, &y.value ) ); },
				[]( void* f, const void* fallback, const ext::json::Value& j ) {
					auto& o = *(Optional<T>*) f;
					const auto& d = *(const Optional<T>*) fallback;
					if ( j.is_null() ) { o = d; return true; }
					const auto& codec = codecOf<T>();
					if ( !( codec.assign ? codec.assign( &o.value, &d.value, j ) : codec.read( &o.value, j ) ) ) return false;
					o.set = true;
					return true;
				},
				[]( const void* f, uf::stl::writer& w ) { const auto& o = *(const Optional<T>*) f; bytes::put( w, o.set ); if ( o.set ) codecOf<T>().pack( &o.value, w ); },
				[]( void* f, uf::stl::reader& r ) { auto& o = *(Optional<T>*) f; bytes::get( r, o.set ); return !o.set || codecOf<T>().unpack( &o.value, r ); } }; }
		};
	}
}

namespace {
	// how a slot holds its type: made, made as a copy, unmade
	struct Keep {
		const uf::property::Codec* codec;
		void (*make)( void* );
		void (*copy)( void*, const void* );
		void (*unmake)( void* );
	};
	template<typename T> const Keep& keepOf() {
		static_assert( sizeof( T ) <= sizeof( uf::property::Slot ) && alignof( T ) <= alignof( uf::property::Slot ) );
		static const Keep keep{ &uf::property::codecOf<T>(), []( void* p ) { ::new ( p ) T(); }, []( void* p, const void* from ) { ::new ( p ) T( *(const T*) from ); }, []( void* p ) { ( (T*) p )->~T(); } };
		return keep;
	}
	template<typename T> const Keep& keepOf( bool optional ) { return optional ? keepOf<uf::property::Optional<T>>() : keepOf<T>(); }
	const Keep& keepOf( uf::property::Type type, bool optional ) {
		using Type = uf::property::Type;
		switch ( type ) {
			case Type::BOOL: return keepOf<bool>( optional );
			case Type::INT: return keepOf<int64_t>( optional );
			case Type::FLOAT: return keepOf<double>( optional );
			case Type::STRING: return keepOf<uf::stl::string>( optional );
			case Type::VEC2: return keepOf<pod::Vector2f>( optional );
			case Type::VEC3: return keepOf<pod::Vector3f>( optional );
			case Type::VEC4: return keepOf<pod::Vector4f>( optional );
			case Type::NUMBERS: return keepOf<uf::stl::vector<double>>( optional );
			case Type::STRINGS: return keepOf<uf::stl::vector<uf::stl::string>>( optional );
			default: return keepOf<ext::json::Value>(); // (a null is its nothing)
		}
	}
	// the place of each slot (a property's address: its slot of the values given)
	template<size_t I> void* slotAt( void* object ) { return static_cast<uf::property::Slot*>( object ) + I; }
	template<size_t... I> constexpr std::array<void* (*)( void* ), sizeof...( I )> addressesOf( std::index_sequence<I...> ) { return { &slotAt<I>... }; }
	constexpr auto addresses = addressesOf( std::make_index_sequence<uf::property::SLOTS>{} );

	void made( uf::property::Values& values, const uf::property::Declared* declared, const uf::property::Values* from ) {
		values.declared = declared;
		if ( !declared ) return;
		values.slots.resize( declared->types.size() );
		for ( size_t i = 0; i < values.slots.size(); ++i ) {
			const auto& keep = ::keepOf( declared->types[i], declared->optional[i] );
			if ( from ) keep.copy( &values.slots[i], &from->slots[i] ); else keep.make( &values.slots[i] );
		}
	}
	void unmade( uf::property::Values& values ) {
		if ( values.declared ) for ( size_t i = 0; i < values.slots.size(); ++i ) ::keepOf( values.declared->types[i], values.declared->optional[i] ).unmake( &values.slots[i] );
		values.slots.clear();
		values.declared = nullptr;
	}

	// a change of one of an entity's: told to what it has of that table (its own copy of what is told: that may give the entity another table)
	void changedOf( uf::Entity& entity, const uf::property::Property& property ) {
		auto* declarations = uf::property::declarationsOf( entity );
		if ( !declarations ) return;
		for ( auto& values : declarations->tables ) {
			if ( !values.declared || !values.declared->has( property ) ) continue;
			if ( !values.changed ) return;
			const auto changed = values.changed;
			changed( entity, values, property );
			return;
		}
	}
	struct Registry {
		std::mutex mutex;
		uf::stl::unordered_map<uf::stl::string, uf::property::Declared*> tables;
	};
	Registry& registry() { static auto* kept = new Registry; return *kept; } // (never let go: what has values points at their tables)
}

uf::property::Values::Values( const Declared& declared, const Values* from ) { ::made( *this, &declared, from ); }
uf::property::Values::Values( const Values& other ) : changed( other.changed ) { ::made( *this, other.declared, &other ); }
uf::property::Values::Values( Values&& other ) noexcept : declared( other.declared ), slots( std::move( other.slots ) ), changed( std::move( other.changed ) ) {
	other.declared = nullptr;
	other.slots.clear();
}
uf::property::Values& uf::property::Values::operator=( const Values& other ) {
	if ( this == &other ) return *this;
	::unmade( *this );
	::made( *this, other.declared, &other );
	changed = other.changed;
	return *this;
}
uf::property::Values& uf::property::Values::operator=( Values&& other ) noexcept {
	if ( this == &other ) return *this;
	::unmade( *this );
	declared = other.declared;
	slots = std::move( other.slots );
	changed = std::move( other.changed );
	other.declared = nullptr;
	other.slots.clear();
	return *this;
}
uf::property::Values::~Values() { ::unmade( *this ); }

uf::property::Property& uf::property::Declared::add( const uf::stl::string& name, const uf::stl::string& description, Type type, bool optional, const ext::json::Value& fallback ) {
	if ( type == Type::JSON ) optional = false;
	const size_t at = std::min( table.properties.size(), SLOTS - 1 ); // (its caller keeps to SLOTS)
	auto& property = table.properties.emplace_back( name.c_str(), description.c_str() );
	property.codec = ::keepOf( type, optional ).codec;
	property.address = ::addresses[at];
	types.emplace_back( type );
	this->optional.emplace_back( optional );
	fallbacks.emplace_back( fallback );
	return property;
}
const char* uf::property::Declared::intern( const uf::stl::string& text ) {
	for ( const auto& s : strings ) if ( s == text ) return s.c_str();
	return strings.emplace_back( text ).c_str();
}

const uf::property::Declared* uf::property::declare( const uf::stl::string& key, Declared&& made, uf::stl::string* why ) {
	auto& kept = ::registry();
	std::lock_guard<std::mutex> lock( kept.mutex );
	if ( auto it = kept.tables.find( key ); it != kept.tables.end() ) return it->second;
	if ( made.table.properties.size() > SLOTS ) { if ( why ) *why = FMT_FORMAT( "{} properties, more than {}", made.table.properties.size(), SLOTS ); return nullptr; }
	auto* declared = new Declared( std::move( made ) );
	// its defaults: each made, then set to what it was declared with (a name, a range, a choice: as a set checks it)
	declared->defaults = Values( *declared );
	for ( size_t i = 0; i < declared->table.properties.size(); ++i ) {
		if ( declared->fallbacks[i].is_null() ) continue;
		const auto said = uf::property::set( declared->table, declared->defaults.object(), declared->table.properties[i].name, declared->fallbacks[i] );
		if ( said.empty() ) continue;
		if ( why ) *why = FMT_FORMAT( "its default: {}", said );
		delete declared;
		return nullptr;
	}
	declared->table.defaults = declared->defaults.object();
	declared->binding = { &declared->table, nullptr, &::changedOf }; // (no `of`: an entity's are found by its Declarations)
	kept.tables[key] = declared;
	return declared;
}
const uf::property::Declared* uf::property::declared( const uf::stl::string& key ) {
	auto& kept = ::registry();
	std::lock_guard<std::mutex> lock( kept.mutex );
	const auto it = kept.tables.find( key );
	return it == kept.tables.end() ? nullptr : it->second;
}

uf::property::Values* uf::property::Declarations::find( const Declared& declared ) {
	for ( auto& values : tables ) if ( values.declared == &declared ) return &values;
	return nullptr;
}
uf::property::Values* uf::property::Declarations::find( const uf::stl::string& name ) {
	for ( auto& values : tables ) if ( values.declared && values.declared->table.name == name ) return &values;
	return nullptr;
}
uf::property::Declarations* uf::property::declarationsOf( uf::Entity& entity ) {
	return entity.hasComponent<Declarations>() ? &entity.getComponent<Declarations>() : nullptr;
}
uf::property::Values& uf::property::attach( uf::Entity& entity, const Declared& declared ) {
	auto& declarations = entity.getComponent<Declarations>();
	if ( auto* values = declarations.find( declared ) ) return *values;
	auto& values = declarations.tables.emplace_back( declared, &declared.defaults );
	uf::property::load( declared.table, values.object(), uf::description::pendingOf( entity ) ); // (what its description says that its scripts claim)
	return values;
}
