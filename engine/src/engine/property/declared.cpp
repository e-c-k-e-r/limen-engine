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
		// optional values: the value's codec, null when unset; a set's null takes the fallback
		template<typename T> struct CodecOf<Optional<T>> {
			static Codec make() { Codec c = { codecOf<T>().kind, codecOf<T>().type,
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
				[]( void* f, uf::stl::reader& r ) { auto& o = *(Optional<T>*) f; bytes::get( r, o.set ); return !o.set || codecOf<T>().unpack( &o.value, r ); } };
				c.shape = []( const void* f ) { const auto& o = *(const Optional<T>*) f; return o.set ? shape::of( codecOf<T>(), &o.value ) : (size_t) shape::NONE; };
				c.files = []( const void* f, uint8_t files, const Found& found ) { const auto& o = *(const Optional<T>*) f; if ( const auto of = codecOf<T>().files; of && o.set ) of( &o.value, files, found ); };
				return c; }
		};
	}
}

namespace {
	// how a slot constructs, copies and destroys its type
	struct Lifetime {
		const uf::property::Codec* codec;
		void (*construct)( void* );
		void (*copy)( void*, const void* );
		void (*destroy)( void* );
	};
	template<typename T> const Lifetime& lifetimeOf() {
		static_assert( sizeof( T ) <= sizeof( uf::property::Slot ) && alignof( T ) <= alignof( uf::property::Slot ) );
		static const Lifetime lifetime{ &uf::property::codecOf<T>(), []( void* p ) { ::new ( p ) T(); }, []( void* p, const void* from ) { ::new ( p ) T( *(const T*) from ); }, []( void* p ) { ( (T*) p )->~T(); } };
		return lifetime;
	}
	template<typename T> const Lifetime& lifetimeOf( bool optional ) { return optional ? lifetimeOf<uf::property::Optional<T>>() : lifetimeOf<T>(); }
	const Lifetime& lifetimeOf( uf::property::Type type, bool optional ) {
		using Type = uf::property::Type;
		switch ( type ) {
			case Type::BOOL: return lifetimeOf<bool>( optional );
			case Type::INT: return lifetimeOf<int64_t>( optional );
			case Type::FLOAT: return lifetimeOf<double>( optional );
			case Type::STRING: return lifetimeOf<uf::stl::string>( optional );
			case Type::VEC2: return lifetimeOf<pod::Vector2f>( optional );
			case Type::VEC3: return lifetimeOf<pod::Vector3f>( optional );
			case Type::VEC4: return lifetimeOf<pod::Vector4f>( optional );
			case Type::NUMBERS: return lifetimeOf<uf::stl::vector<double>>( optional );
			case Type::STRINGS: return lifetimeOf<uf::stl::vector<uf::stl::string>>( optional );
			case Type::ENTITY: return lifetimeOf<pod::Resolvable<uf::Entity>>(); // none is its unset
			default: return lifetimeOf<ext::json::Value>(); // null is its unset
		}
	}
	// each property's address: its slot in the values
	template<size_t I> void* slotAt( void* object ) { return static_cast<uf::property::Slot*>( object ) + I; }
	template<size_t... I> constexpr std::array<void* (*)( void* ), sizeof...( I )> addressesOf( std::index_sequence<I...> ) { return { &slotAt<I>... }; }
	constexpr auto addresses = addressesOf( std::make_index_sequence<uf::property::SLOTS>{} );

	void initialize( uf::property::Values& values, const uf::property::Declared* declared, const uf::property::Values* from ) {
		values.declared = declared;
		if ( !declared ) return;
		values.slots.resize( declared->types.size() );
		for ( size_t i = 0; i < values.slots.size(); ++i ) {
			const auto& lifetime = ::lifetimeOf( declared->types[i], declared->optional[i] );
			if ( from ) lifetime.copy( &values.slots[i], &from->slots[i] ); else lifetime.construct( &values.slots[i] );
		}
	}
	void release( uf::property::Values& values ) {
		if ( values.declared ) for ( size_t i = 0; i < values.slots.size(); ++i ) ::lifetimeOf( values.declared->types[i], values.declared->optional[i] ).destroy( &values.slots[i] );
		values.slots.clear();
		values.declared = nullptr;
	}

	// forwards a change to the entity's values of that table, through a copy of the callback: it may add another table to the entity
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
	Registry& registry() { static auto* instance = new Registry; return *instance; } // leaked on purpose: values point at their tables
}

uf::property::Values::Values( const Declared& declared, const Values* from ) { ::initialize( *this, &declared, from ); }
uf::property::Values::Values( const Values& other ) : changed( other.changed ) { ::initialize( *this, other.declared, &other ); }
uf::property::Values::Values( Values&& other ) noexcept : declared( other.declared ), slots( std::move( other.slots ) ), changed( std::move( other.changed ) ) {
	other.declared = nullptr;
	other.slots.clear();
}
uf::property::Values& uf::property::Values::operator=( const Values& other ) {
	if ( this == &other ) return *this;
	::release( *this );
	::initialize( *this, other.declared, &other );
	changed = other.changed;
	return *this;
}
uf::property::Values& uf::property::Values::operator=( Values&& other ) noexcept {
	if ( this == &other ) return *this;
	::release( *this );
	declared = other.declared;
	slots = std::move( other.slots );
	changed = std::move( other.changed );
	other.declared = nullptr;
	other.slots.clear();
	return *this;
}
uf::property::Values::~Values() { ::release( *this ); }

uf::property::Property& uf::property::Declared::add( const uf::stl::string& name, const uf::stl::string& description, Type type, bool optional, const ext::json::Value& fallback ) {
	if ( type == Type::JSON || type == Type::ENTITY ) optional = false;
	const size_t at = std::min( table.properties.size(), SLOTS - 1 ); // callers stay within SLOTS
	auto& property = table.properties.emplace_back( name.c_str(), description.c_str() );
	property.codec = ::lifetimeOf( type, optional ).codec;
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

const uf::property::Declared* uf::property::declare( const uf::stl::string& key, Declared&& declaration, uf::stl::string* why ) {
	auto& registry = ::registry();
	std::lock_guard<std::mutex> lock( registry.mutex );
	if ( auto it = registry.tables.find( key ); it != registry.tables.end() ) return it->second;
	if ( declaration.table.properties.size() > SLOTS ) { if ( why ) *why = FMT_FORMAT( "{} properties, more than {}", declaration.table.properties.size(), SLOTS ); return nullptr; }
	auto* declared = new Declared( std::move( declaration ) );
	// defaults: each slot built, then set to its declared default, checked as a set checks it
	declared->defaults = Values( *declared );
	for ( size_t i = 0; i < declared->table.properties.size(); ++i ) {
		if ( declared->fallbacks[i].is_null() ) continue;
		const auto error = uf::property::set( declared->table, declared->defaults.object(), declared->table.properties[i].name, declared->fallbacks[i] );
		if ( error.empty() ) continue;
		if ( why ) *why = FMT_FORMAT( "its default: {}", error );
		delete declared;
		return nullptr;
	}
	declared->table.defaults = declared->defaults.object();
	declared->binding = { &declared->table, nullptr, &::changedOf }; // no `of`: an entity's are found through its Declarations
	registry.tables[key] = declared;
	return declared;
}
const uf::property::Declared* uf::property::declared( const uf::stl::string& key ) {
	auto& registry = ::registry();
	std::lock_guard<std::mutex> lock( registry.mutex );
	const auto it = registry.tables.find( key );
	return it == registry.tables.end() ? nullptr : it->second;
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
	uf::property::load( declared.table, values.object(), uf::description::pendingOf( entity ) ); // the description keys its scripts claim
	return values;
}
