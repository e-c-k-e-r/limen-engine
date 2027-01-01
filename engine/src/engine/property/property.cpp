#include <limen/engine/property/property.h>
#include <limen/engine/property/declared.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/math/hash.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <new>
#include <atomic>
#include <memory>
#include <mutex>
#include <limen/utils/memory/unordered_map.h>

namespace {
	// the value at a path, null if missing: indexing json would insert it
	const ext::json::Value* at( const ext::json::Value& json, const limen::stl::vector<limen::stl::string>& path ) {
		const ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() || !v->contains( key ) ) return NULL;
			v = &(*v)[key];
		}
		return v;
	}
	ext::json::Value& ensure( ext::json::Value& json, const limen::stl::vector<limen::stl::string>& path ) {
		ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() ) *v = ext::json::Value();
			v = &(*v)[key];
		}
		return *v;
	}
	// erases the path and any parent it leaves empty; siblings stay
	void erased( ext::json::Value& json, const limen::stl::vector<limen::stl::string>& path, size_t depth = 0 ) {
		if ( !json.is_object() || depth >= path.size() || !json.contains( path[depth] ) ) return;
		if ( depth + 1 == path.size() ) { json.erase( path[depth] ); return; }
		auto& child = json[path[depth]];
		erased( child, path, depth + 1 );
		if ( child.is_object() && child.empty() ) json.erase( path[depth] );
	}
	bool same( const char* a, const limen::stl::string& b ) {
		if ( std::strlen( a ) != b.size() ) return false;
		for ( size_t i = 0; i < b.size(); ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}
	// a named property's number from its name in any case, or the number as is
	bool unnamed( const limen::property::Property& property, const ext::json::Value& json, ext::json::Value& out ) {
		if ( property.names.empty() || !json.is_string() ) { out = json; return true; }
		const auto name = json.get<limen::stl::string>();
		for ( const auto& n : property.names ) if ( same( n.name, name ) ) { out = n.value; return true; }
		return false;
	}
	// with a fallback, a set's read: null takes the fallback; reads in place since copying a list or object would copy every level below again
	bool readInto( const limen::property::Property& property, void* object, const ext::json::Value& json, const void* fallback = NULL ) {
		ext::json::Value named;
		const ext::json::Value* value = &json;
		if ( !property.names.empty() && json.is_string() ) {
			if ( !unnamed( property, json, named ) ) return false;
			value = &named;
		}
		if ( fallback && property.codec->assigns ) return property.codec->assign( property.in( object ), property.in( fallback ), *value );
		return property.codec->read( property.in( object ), *value );
	}
	ext::json::Value written( const limen::property::Property& property, const void* object ) {
		ext::json::Value json;
		property.codec->write( property.in( object ), json );
		if ( !property.names.empty() && json.is_number() ) {
			const int64_t value = json.get<int64_t>();
			for ( const auto& n : property.names ) if ( n.value == value ) { json = n.name; break; }
		}
		return json;
	}
}

limen::property::Property::Property( const char* name, const char* description ) : name( name ), description( description ) {
	path = limen::string::split( this->name, "." );
}
limen::property::Property& limen::property::Property::min( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["min"] = v; return *this; }
limen::property::Property& limen::property::Property::max( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["max"] = v; return *this; }
limen::property::Property& limen::property::Property::among( std::initializer_list<const char*> choices ) {
	emptyList( values );
	for ( const char* choice : choices ) values.emplace_back( limen::stl::string( choice ) );
	return *this;
}
limen::property::Property& limen::property::Property::among( const ext::json::Value& choices ) {
	values = choices;
	return *this;
}
limen::property::Property& limen::property::Property::named( std::initializer_list<limen::property::Name> list ) {
	names.assign( list.begin(), list.end() );
	emptyList( values );
	for ( const auto& n : names ) values.emplace_back( limen::stl::string( n.name ) );
	return *this;
}

bool limen::property::Property::called( const limen::stl::string& as ) const {
	if ( name == as ) return true;
	for ( const auto& older : formerly ) if ( older == as ) return true;
	return false;
}

const limen::property::Property* limen::property::Table::find( const limen::stl::string& name ) const {
	for ( const auto& property : properties ) if ( property.name == name ) return &property;
	for ( const auto& property : properties ) if ( property.called( name ) ) return &property; // a former name
	return NULL;
}

void limen::property::load( const limen::property::Table& table, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		const auto* value = ::at( json, property.path );
		for ( size_t i = 0; ( !value || value->is_null() ) && i < property.formerly.size(); ++i ) value = ::at( json, limen::string::split( property.formerly[i], "." ) ); // an older file's name for it
		if ( !value || value->is_null() ) continue;
		if ( !changed ) { ::readInto( property, object, *value ); continue; }
		const auto was = ::written( property, object );
		if ( ::readInto( property, object, *value ) && ::written( property, object ) != was ) changed( property );
	}
}
void limen::property::save( const limen::property::Table& table, const void* object, ext::json::Value& json, bool all ) {
	for ( const auto& property : table.properties ) {
		if ( !all && isDefault( table, object, property ) ) ::erased( json, property.path );
		else ::ensure( json, property.path ) = ::written( property, object );
		for ( const auto& older : property.formerly ) ::erased( json, limen::string::split( older, "." ) ); // written under its own name now
	}
}
namespace {
	// copies `from`'s field into the object's: an assign of null takes the fallback, else a write then a read
	void copied( const limen::property::Property& property, void* object, const void* from ) {
		if ( property.codec->assigns ) { property.codec->assign( property.in( object ), property.in( from ), ext::json::Value() ); return; }
		ext::json::Value json;
		property.codec->write( property.in( from ), json );
		property.codec->read( property.in( object ), json );
	}
}
void limen::property::reload( const limen::property::Table& table, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		const auto* value = ::at( json, property.path );
		for ( size_t i = 0; ( !value || value->is_null() ) && i < property.formerly.size(); ++i ) value = ::at( json, limen::string::split( property.formerly[i], "." ) );
		const bool present = value && !value->is_null();
		if ( !present && !table.defaults ) continue;
		const auto was = changed ? ::written( property, object ) : ext::json::Value();
		if ( table.defaults ) ::copied( property, object, table.defaults ); // read over the default: a short vector keeps the default's rest
		if ( present ) ::readInto( property, object, *value );
		if ( changed && ::written( property, object ) != was ) changed( property );
	}
}
void limen::property::copy( const limen::property::Table& table, void* into, const void* from, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		if ( property.codec->equal( property.in( into ), property.in( from ) ) ) continue;
		::copied( property, into, from );
		if ( changed ) changed( property );
	}
}
limen::property::Table limen::property::under( const limen::property::Table& table, const limen::stl::string& prefix, const limen::stl::string& name ) {
	Table part;
	part.name = name;
	part.defaults = table.defaults;
	part.size = table.size;
	part.align = table.align;
	part.construct = table.construct;
	part.destroy = table.destroy;
	const auto start = prefix + ".";
	const auto past = [&]( const limen::stl::string& n ) { return n.size() > start.size() && n.compare( 0, start.size(), start ) == 0; };
	for ( const auto& property : table.properties ) {
		if ( !past( property.name ) ) continue;
		Property p = property;
		p.name = property.name.substr( start.size() );
		p.path = limen::string::split( p.name, "." );
		p.formerly.clear();
		for ( const auto& older : property.formerly ) if ( past( older ) ) p.formerly.emplace_back( older.substr( start.size() ) );
		part.properties.emplace_back( std::move( p ) );
	}
	return part;
}

limen::property::Table limen::property::prefixed( const limen::property::Table& table, const limen::stl::string& prefix, const limen::stl::string& name ) {
	Table whole = table;
	whole.name = name;
	for ( auto& property : whole.properties ) {
		property.name = prefix + "." + property.name;
		property.path = limen::string::split( property.name, "." );
		for ( auto& older : property.formerly ) older = prefix + "." + older;
	}
	return whole;
}
void limen::property::erase( ext::json::Value& json, const limen::stl::string& path ) { ::erased( json, limen::string::split( path, "." ) ); }

namespace {
	limen::stl::vector<limen::property::Binding>& bindings() { static limen::stl::vector<limen::property::Binding> list; return list; }
	std::atomic<size_t> bindingsRevision{ 1 };

	// the bound tables' properties by name (a former name too), each name's in the order their tables were bound, a table's property of that name before
	// one it was a former name of: what find() reads instead of every table's every name, which was ~2 ms a frame of the Dreamcast's dctest (a script's
	// few reads a frame). Made again when a table is bound or let go; the ones before it kept (few: tables are bound at start and as add-ons load)
	struct Index {
		size_t revision = 0;
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<std::pair<size_t, const limen::property::Property*>>> byName;
	};
	std::atomic<const Index*> published{ nullptr };
	std::mutex indexMutex;
	const Index& indexed() {
		const size_t revision = ::bindingsRevision.load();
		const Index* current = ::published.load( std::memory_order_acquire );
		if ( current && current->revision == revision ) return *current;
		std::lock_guard<std::mutex> lock( ::indexMutex );
		current = ::published.load( std::memory_order_acquire );
		if ( current && current->revision == revision ) return *current;
		static limen::stl::vector<std::unique_ptr<Index>> kept;
		auto made = std::make_unique<Index>();
		made->revision = revision;
		const auto& list = ::bindings();
		for ( size_t b = 0; b < list.size(); ++b ) {
			if ( !list[b].table ) continue;
			limen::stl::unordered_map<limen::stl::string, const limen::property::Property*> own; // (its first of a name, then of a former name not one of its names)
			for ( const auto& property : list[b].table->properties ) own.emplace( property.name, &property );
			for ( const auto& property : list[b].table->properties ) for ( const auto& older : property.formerly ) own.emplace( older, &property );
			for ( const auto& [ name, property ] : own ) made->byName[name].emplace_back( b, property );
		}
		::published.store( made.get(), std::memory_order_release );
		kept.emplace_back( std::move( made ) );
		return *kept.back();
	}
}
const limen::stl::vector<limen::property::Binding>& limen::property::bindings() { return ::bindings(); }
size_t limen::property::bindingsRevision() { return ::bindingsRevision.load(); }
bool limen::property::read( const limen::property::Property& property, void* object, const ext::json::Value& json ) { return ::readInto( property, object, json ); }
ext::json::Value limen::property::write( const limen::property::Property& property, const void* object ) { return ::written( property, object ); }
void limen::property::bind( const limen::property::Binding& binding ) {
	++::bindingsRevision;
	bool found = false;
	for ( auto& b : ::bindings() ) if ( b.table == binding.table ) { b = binding; found = true; break; }
	if ( !found ) ::bindings().emplace_back( binding );
	++::bindingsRevision; // (again after: an index made meanwhile is of the list as it was)
}
bool limen::property::unbind( const limen::property::Table* table ) {
	if ( !table ) return false;
	auto& list = ::bindings();
	auto it = std::find_if( list.begin(), list.end(), [&]( const limen::property::Binding& b ){ return b.table == table; } );
	if ( it == list.end() ) return false;
	list.erase( it );
	++::bindingsRevision;
	++::bindingsRevision; // (as bind's)
	return true;
}
limen::stl::vector<limen::property::Bound> limen::property::of( limen::Entity& entity ) {
	limen::stl::vector<Bound> out;
	for ( const auto& b : ::bindings() ) if ( void* object = b.of( entity ) ) out.push_back( { &b, object, NULL } );
	if ( auto* declarations = limen::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) if ( values.declared ) out.push_back( { &values.declared->binding, values.object(), NULL } ); // a script's
	return out;
}
limen::property::Bound limen::property::find( limen::Entity& entity, const limen::stl::string& name ) {
	const auto& index = ::indexed();
	const auto& list = ::bindings();
	if ( auto found = index.byName.find( name ); found != index.byName.end() ) for ( const auto& [ b, property ] : found->second ) {
		if ( b >= list.size() ) continue;
		if ( void* object = list[b].of( entity ) ) return { &list[b], object, property };
	}
	if ( auto* declarations = limen::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) {
		if ( !values.declared ) continue;
		if ( const auto* property = values.declared->table.find( name ) ) return { &values.declared->binding, values.object(), property };
	}
	return {};
}
ext::json::Value limen::property::get( limen::Entity& entity, const limen::stl::string& name ) {
	const auto bound = limen::property::find( entity, name );
	return bound.binding ? ::written( *bound.property, bound.object ) : ext::json::Value();
}
limen::stl::string limen::property::set( limen::Entity& entity, const limen::stl::string& name, const ext::json::Value& value ) {
	const auto bound = limen::property::find( entity, name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", name );
	const Property* which = NULL;
	const auto why = limen::property::set( *bound.binding->table, bound.object, name, value, &which );
	if ( why.empty() && which && bound.binding->changed ) bound.binding->changed( entity, *which );
	return why;
}
bool limen::property::pack( limen::Entity& entity, const limen::stl::string& name, limen::stl::vector<uint8_t>& out ) {
	const auto bound = limen::property::find( entity, name );
	out.clear();
	if ( !bound.binding ) return false;
	limen::stl::writer w( out );
	bound.property->codec->pack( bound.property->in( bound.object ), w );
	return true;
}
limen::stl::string limen::property::unpack( limen::Entity& entity, const limen::stl::string& name, const limen::stl::vector<uint8_t>& bytes ) {
	const auto bound = limen::property::find( entity, name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", name );
	limen::stl::reader r( bytes.data(), bytes.size() );
	if ( !bound.property->codec->unpack( bound.property->in( bound.object ), r ) ) return FMT_FORMAT( "its {} could not be read", name );
	if ( bound.binding->changed ) bound.binding->changed( entity, *bound.property );
	return "";
}
bool limen::property::isDefault( const limen::property::Table& table, const void* object, const limen::property::Property& property ) {
	return table.defaults && property.codec->equal( property.in( object ), property.in( table.defaults ) );
}
ext::json::Value limen::property::fallback( const limen::property::Table& table, const limen::property::Property& property ) {
	return table.defaults ? ::written( property, table.defaults ) : ext::json::Value();
}
ext::json::Value limen::property::get( const limen::property::Table& table, const void* object, const limen::stl::string& name ) {
	const auto* property = table.find( name );
	return property ? ::written( *property, object ) : ext::json::Value();
}
limen::stl::string limen::property::set( const limen::property::Table& table, void* object, const limen::stl::string& name, const ext::json::Value& value, const limen::property::Property** which ) {
	if ( which ) *which = NULL;
	const auto* property = table.find( name );
	if ( !property ) return FMT_FORMAT( "{} has no {}", table.name, name );
	// one of its values, by name too, or a number within its range; null is its default
	const auto& values = property->values;
	if ( values.is_array() && !value.is_null() && ( property->names.empty() || value.is_string() ) ) {
		ext::json::Value v;
		if ( !::unnamed( *property, value, v ) ) return FMT_FORMAT( "{} is not one of {}", ext::json::encode( value ), ext::json::encode( values ) );
	}
	if ( values.is_array() && !value.is_null() && property->names.empty() ) {
		bool among = false;
		for ( size_t i = 0; i < values.size() && !among; ++i ) among = values[i] == value;
		if ( !among ) return FMT_FORMAT( "{} is not one of {}", ext::json::encode( value ), ext::json::encode( values ) );
	}
	if ( values.is_object() && value.is_number() ) {
		const double v = value.get<double>();
		if ( values.contains( "min" ) && v < values["min"].as<double>() ) return FMT_FORMAT( "{} is less than {}", v, values["min"].as<double>() );
		if ( values.contains( "max" ) && v > values["max"].as<double>() ) return FMT_FORMAT( "{} is more than {}", v, values["max"].as<double>() );
	}
	if ( !::readInto( *property, object, value, table.defaults ) ) return FMT_FORMAT( "{} is not a {} ({})", ext::json::encode( value ), property->codec->type, property->name );
	if ( which ) *which = property;
	return "";
}

void limen::property::filesIn( const Property& property, const void* field, const Found& found ) {
	if ( property.findFiles ) property.findFiles( field, found );
	else if ( property.codec && property.codec->names ) property.codec->files( field, property.files, found );
}
void limen::property::filesOf( const ext::json::Value& value, uint8_t files, const Found& found ) {
	if ( value.is_string() ) { if ( files & Property::STRINGS ) found( value.as<limen::stl::string>() ); return; }
	if ( ext::json::isObject( value ) && ( files & Property::KEYS ) ) for ( const auto& [ key, member ] : value.items() ) found( key );
	if ( ( files & Property::STRINGS ) && ( ext::json::isArray( value ) || ext::json::isObject( value ) ) ) for ( const auto& member : value ) filesOf( member, Property::STRINGS, found );
}
size_t limen::property::shape::of( const ext::json::Value& value ) {
	if ( ext::json::isArray( value ) ) return list( value.size(), [&]( size_t i ) { return of( value[i] ); } );
	if ( !ext::json::isObject( value ) ) return value.is<bool>() ? BOOL : value.is<int64_t>( true ) ? INTEGER : value.is<double>( true ) ? FLOAT : value.is<limen::stl::string>() ? STRING : NONE;
	size_t seed = OBJECT;
	for ( const auto& [ key, member ] : value.items() ) limen::hash( seed, key, of( member ) );
	return seed;
}

void limen::property::bytes::put( limen::stl::writer& w, const ext::json::Value& json ) {
	limen::stl::string encoded;
	ext::json::EncodingSettings settings;
	settings.encoding = "msgpack";
	ext::json::encode( json, encoded, settings );
	w.string( encoded );
}
bool limen::property::bytes::get( limen::stl::reader& r, ext::json::Value& json ) {
	const auto encoded = r.string();
	if ( !r.ok() ) return false;
	ext::json::DecodingSettings settings;
	settings.encoding = "msgpack";
	json = ext::json::Value();
	if ( !encoded.empty() ) ext::json::decode( json, encoded, settings );
	return true;
}
// each non-default one: name hash, varint length, bytes; each packed from its own start so float padding matches the reader's window
void limen::property::packAll( const limen::property::Table& table, const void* object, limen::stl::writer& w ) {
	size_t count = 0;
	for ( const auto& property : table.properties ) if ( !isDefault( table, object, property ) ) ++count;
	w.varint( count );
	limen::stl::writer part;
	for ( const auto& property : table.properties ) {
		if ( isDefault( table, object, property ) ) continue;
		part.clear();
		property.codec->pack( property.in( object ), part );
		w.u32( limen::algo::fnv1a<uint32_t>( property.name ) );
		w.varint( part.size() );
		w.bytes( part.data().data(), part.size() );
	}
}
bool limen::property::unpackAll( const limen::property::Table& table, void* object, limen::stl::reader& r ) {
	if ( table.defaults ) limen::property::copy( table, object, table.defaults ); // absent ones are default, whatever they were
	const size_t count = (size_t) r.varint();
	const size_t size = table.properties.size();
	size_t next = 0; // search from after the last match: they are written in table order
	for ( size_t i = 0; i < count && r.ok(); ++i ) {
		const uint32_t hash = r.u32();
		const size_t length = (size_t) r.varint();
		if ( !r.ok() || length > r.remaining() ) return false;
		auto inside = r.window( length );
		for ( size_t k = 0; k < size; ++k ) {
			const auto& property = table.properties[( next + k ) % size];
			if ( limen::algo::fnv1a<uint32_t>( property.name ) != hash ) continue;
			if ( !property.codec->unpack( property.in( object ), inside ) ) return false;
			next = ( next + k + 1 ) % size;
			break;
		}
	}
	return r.ok();
}

// the kinds' codecs: one implementation for every list, map and described struct, over what its type's ops block gives
namespace {
	// a temporary of a type, in place: a read or unpack fills it then moves it into the field, so a failure leaves the field as it was
	struct Temporary {
		const limen::property::kinds::Type& type;
		alignas( std::max_align_t ) unsigned char storage[64];
		void* at;
		explicit Temporary( const limen::property::kinds::Type& t ) : type( t ),
			at( t.size <= sizeof storage && t.align <= alignof( std::max_align_t ) ? (void*) storage : ::operator new( t.size, std::align_val_t( t.align ) ) ) { type.construct( at ); }
		~Temporary() { type.destroy( at ); if ( at != (void*) storage ) ::operator delete( at, std::align_val_t( type.align ) ); }
		Temporary( const Temporary& ) = delete;
		Temporary& operator=( const Temporary& ) = delete;
	};
	// a map's entries in key order: what its bytes, shape and files go by, whatever the map's own order
	struct Entry { const limen::stl::string* key; const void* value; };
	limen::stl::vector<Entry> ordered( const limen::property::kinds::Map& ops, const void* map ) {
		limen::stl::vector<Entry> out;
		out.reserve( ops.size( map ) );
		ops.each( map, []( void* context, const limen::stl::string& key, const void* value ) { ( (limen::stl::vector<Entry>*) context )->push_back( { &key, value } ); }, &out );
		std::sort( out.begin(), out.end(), []( const Entry& a, const Entry& b ) { return *a.key < *b.key; } );
		return out;
	}
}

// each kind's functions take the codec and find their type's ops block in it
namespace limen::property::kinds {
	namespace {
		// lists: a JSON array, packed as a count then each element
		const List& listOps( const Codec& c ) { return *(const List*) c.ops; }
		bool listRead( const Codec& c, void* field, const ext::json::Value& j ) {
			if ( !j.is_array() ) return false;
			const auto& ops = listOps( c );
			::Temporary read( ops.type );
			ops.resize( read.at, j.size() );
			const auto& element = ops.element();
			for ( size_t i = 0; i < j.size(); ++i ) if ( !element.read( ops.at( read.at, i ), j[i] ) ) return false;
			ops.type.move( field, read.at );
			return true;
		}
		void listWrite( const Codec& c, const void* field, ext::json::Value& j ) {
			const auto& ops = listOps( c );
			limen::property::emptyList( j );
			const auto& element = ops.element();
			const size_t n = ops.size( field );
			for ( size_t i = 0; i < n; ++i ) element.write( ops.at( field, i ), j.emplace_back() );
		}
		bool listEqual( const Codec& c, const void* a, const void* b ) {
			const auto& ops = listOps( c );
			const size_t n = ops.size( a );
			if ( n != ops.size( b ) ) return false;
			const auto& element = ops.element();
			for ( size_t i = 0; i < n; ++i ) if ( !element.equal( ops.at( a, i ), ops.at( b, i ) ) ) return false;
			return true;
		}
		bool listAssign( const Codec& c, void* field, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return listRead( c, field, j );
			listOps( c ).type.copy( field, fallback );
			return true;
		}
		void listPack( const Codec& c, const void* field, limen::stl::writer& w ) {
			const auto& ops = listOps( c );
			const size_t n = ops.size( field );
			w.varint( n );
			const auto& element = ops.element();
			for ( size_t i = 0; i < n; ++i ) element.pack( ops.at( field, i ), w );
		}
		bool listUnpack( const Codec& c, void* field, limen::stl::reader& r ) {
			const auto& ops = listOps( c );
			const size_t n = (size_t) r.varint();
			if ( !r.ok() || n > r.remaining() ) return false; // each element is at least a byte
			::Temporary read( ops.type );
			ops.resize( read.at, n );
			const auto& element = ops.element();
			for ( size_t i = 0; i < n; ++i ) if ( !element.unpack( ops.at( read.at, i ), r ) ) return false;
			ops.type.move( field, read.at );
			return true;
		}
		size_t listShape( const Codec& c, const void* field ) {
			const auto& ops = listOps( c );
			const auto& element = ops.element();
			return limen::property::shape::list( ops.size( field ), [&]( size_t i ) { return limen::property::shape::of( element, ops.at( field, i ) ); } );
		}
		void listNames( const Codec& c, const void* field, uint8_t files, const Found& found ) {
			const auto& ops = listOps( c );
			const auto& element = ops.element();
			if ( !element.names ) return;
			const size_t n = ops.size( field );
			for ( size_t i = 0; i < n; ++i ) element.files( ops.at( field, i ), files, found );
		}

		// maps: a JSON object; packed as a count then each key and value in key order
		const Map& mapOps( const Codec& c ) { return *(const Map*) c.ops; }
		bool mapRead( const Codec& c, void* field, const ext::json::Value& j ) {
			if ( !j.is_object() ) return false;
			const auto& ops = mapOps( c );
			::Temporary read( ops.type );
			const auto& element = ops.element();
			for ( const auto& [ key, value ] : j.items() ) if ( !element.read( ops.emplace( read.at, key ), value ) ) return false;
			ops.type.move( field, read.at );
			return true;
		}
		void mapWrite( const Codec& c, const void* field, ext::json::Value& j ) {
			const auto& ops = mapOps( c );
			j = ext::json::Value::object();
			struct Context { const Codec& element; ext::json::Value& json; } context{ ops.element(), j };
			ops.each( field, []( void* c, const limen::stl::string& key, const void* value ) { auto& context = *(Context*) c; context.element.write( value, context.json[key] ); }, &context );
		}
		bool mapEqual( const Codec& c, const void* a, const void* b ) {
			const auto& ops = mapOps( c );
			if ( ops.size( a ) != ops.size( b ) ) return false;
			struct Context { const Map& ops; const Codec& element; const void* other; bool same; } context{ ops, ops.element(), b, true };
			ops.each( a, []( void* c, const limen::stl::string& key, const void* value ) {
				auto& context = *(Context*) c;
				if ( !context.same ) return;
				const void* found = context.ops.find( context.other, key );
				if ( !found || !context.element.equal( value, found ) ) context.same = false;
			}, &context );
			return context.same;
		}
		bool mapAssign( const Codec& c, void* field, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return mapRead( c, field, j );
			mapOps( c ).type.copy( field, fallback );
			return true;
		}
		void mapPack( const Codec& c, const void* field, limen::stl::writer& w ) {
			const auto& ops = mapOps( c );
			const auto entries = ::ordered( ops, field );
			w.varint( entries.size() );
			const auto& element = ops.element();
			for ( const auto& entry : entries ) { w.string( *entry.key ); element.pack( entry.value, w ); }
		}
		bool mapUnpack( const Codec& c, void* field, limen::stl::reader& r ) {
			const auto& ops = mapOps( c );
			const size_t n = (size_t) r.varint();
			if ( !r.ok() || n > r.remaining() ) return false;
			::Temporary read( ops.type );
			const auto& element = ops.element();
			for ( size_t i = 0; i < n; ++i ) { auto key = r.string(); if ( !r.ok() || !element.unpack( ops.emplace( read.at, key ), r ) ) return false; }
			ops.type.move( field, read.at );
			return true;
		}
		size_t mapShape( const Codec& c, const void* field ) {
			const auto& ops = mapOps( c );
			size_t seed = limen::property::shape::OBJECT;
			const auto& element = ops.element();
			for ( const auto& entry : ::ordered( ops, field ) ) limen::hash( seed, *entry.key, limen::property::shape::of( element, entry.value ) );
			return seed;
		}
		// its keys when they are files, its values' strings when they are
		void mapNames( const Codec& c, const void* field, uint8_t files, const Found& found ) {
			const auto& ops = mapOps( c );
			const auto& element = ops.element();
			for ( const auto& entry : ::ordered( ops, field ) ) {
				if ( files & Property::KEYS ) found( *entry.key );
				if ( element.names ) element.files( entry.value, files & Property::STRINGS, found );
			}
		}

		// a struct with its own table: a JSON object, absent properties unchanged; packed as its table packs
		const Object& objectOps( const Codec& c ) { return *(const Object*) c.ops; }
		bool objectRead( const Codec& c, void* field, const ext::json::Value& j ) {
			if ( !j.is_object() ) return false;
			limen::property::load( objectOps( c ).table(), field, j );
			return true;
		}
		void objectWrite( const Codec& c, const void* field, ext::json::Value& j ) {
			j = ext::json::Value();
			limen::property::save( objectOps( c ).table(), field, j, true );
		}
		bool objectEqual( const Codec& c, const void* a, const void* b ) {
			for ( const auto& property : objectOps( c ).table().properties ) if ( !property.codec->equal( property.in( a ), property.in( b ) ) ) return false;
			return true;
		}
		bool objectAssign( const Codec& c, void* field, const void* fallback, const ext::json::Value& j ) {
			if ( !j.is_null() ) return objectRead( c, field, j );
			objectOps( c ).copy( field, fallback );
			return true;
		}
		void objectPack( const Codec& c, const void* field, limen::stl::writer& w ) { limen::property::packAll( objectOps( c ).table(), field, w ); }
		bool objectUnpack( const Codec& c, void* field, limen::stl::reader& r ) { return limen::property::unpackAll( objectOps( c ).table(), field, r ); }
		size_t objectShape( const Codec& c, const void* field ) {
			size_t seed = limen::property::shape::OBJECT;
			for ( const auto& property : objectOps( c ).table().properties ) limen::hash( seed, property.name, limen::property::shape::of( *property.codec, property.in( field ) ) );
			return seed;
		}
		void objectNames( const Codec& c, const void* field, uint8_t, const Found& found ) {
			for ( const auto& property : objectOps( c ).table().properties ) limen::property::filesIn( property, property.in( field ), found ); // by its own flags
		}
	}

	Codec codecOf( const List& ops ) {
		Codec c = { Kind::LIST, "list", &listRead, &listWrite, &listEqual, &listAssign, &listPack, &listUnpack };
		c.shapes = &listShape;
		c.names = &listNames;
		c.ops = &ops;
		return c;
	}
	Codec codecOf( const Map& ops ) {
		Codec c = { Kind::OTHER, "map", &mapRead, &mapWrite, &mapEqual, &mapAssign, &mapPack, &mapUnpack };
		c.shapes = &mapShape;
		c.names = &mapNames;
		c.ops = &ops;
		return c;
	}
	Codec codecOf( const Object& ops ) {
		Codec c = { Kind::OTHER, "object", &objectRead, &objectWrite, &objectEqual, &objectAssign, &objectPack, &objectUnpack };
		c.shapes = &objectShape;
		c.names = &objectNames;
		c.ops = &ops;
		return c;
	}
}
