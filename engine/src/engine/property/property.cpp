#include <limen/engine/property/property.h>
#include <limen/engine/property/declared.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/math/hash.h>

#include <cctype>
#include <cstring>

namespace {
	// the value at a path, null if missing: indexing json would insert it
	const ext::json::Value* at( const ext::json::Value& json, const limen::stl::vector<limen::stl::string>& path ) {
		const ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() || !v->contains( key ) ) return NULL;
			v = (const ext::json::Value*) &( (const ext::json::base_value&) *v )[key];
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
		auto& base = (ext::json::base_value&) json;
		if ( depth + 1 == path.size() ) { base.erase( path[depth] ); return; }
		auto& child = (ext::json::Value&) base[path[depth]];
		erased( child, path, depth + 1 );
		if ( child.is_object() && child.empty() ) base.erase( path[depth] );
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
		if ( fallback && property.codec->assign ) return property.codec->assign( property.in( object ), property.in( fallback ), *value );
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
		if ( property.codec->assign ) { property.codec->assign( property.in( object ), property.in( from ), ext::json::Value() ); return; }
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
}
const limen::stl::vector<limen::property::Binding>& limen::property::bindings() { return ::bindings(); }
bool limen::property::read( const limen::property::Property& property, void* object, const ext::json::Value& json ) { return ::readInto( property, object, json ); }
ext::json::Value limen::property::write( const limen::property::Property& property, const void* object ) { return ::written( property, object ); }
void limen::property::bind( const limen::property::Binding& binding ) {
	for ( auto& b : ::bindings() ) if ( b.table == binding.table ) { b = binding; return; }
	::bindings().emplace_back( binding );
}
bool limen::property::unbind( const limen::property::Table* table ) {
	if ( !table ) return false;
	auto& list = ::bindings();
	auto it = std::find_if( list.begin(), list.end(), [&]( const limen::property::Binding& b ){ return b.table == table; } );
	if ( it == list.end() ) return false;
	list.erase( it );
	return true;
}
limen::stl::vector<limen::property::Bound> limen::property::of( limen::Entity& entity ) {
	limen::stl::vector<Bound> out;
	for ( const auto& b : ::bindings() ) if ( void* object = b.of( entity ) ) out.push_back( { &b, object, NULL } );
	if ( auto* declarations = limen::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) if ( values.declared ) out.push_back( { &values.declared->binding, values.object(), NULL } ); // a script's
	return out;
}
limen::property::Bound limen::property::find( limen::Entity& entity, const limen::stl::string& name ) {
	for ( const auto& b : ::bindings() ) {
		const auto* property = b.table->find( name );
		if ( !property ) continue;
		if ( void* object = b.of( entity ) ) return { &b, object, property };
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
		for ( size_t i = 0; i < values.size() && !among; ++i ) among = ( (const ext::json::base_value&) values )[i] == (const ext::json::base_value&) value;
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
	else if ( property.codec && property.codec->files ) property.codec->files( field, property.files, found );
}
void limen::property::filesOf( const ext::json::Value& value, uint8_t files, const Found& found ) {
	if ( value.is_string() ) { if ( files & Property::STRINGS ) found( value.as<limen::stl::string>() ); return; }
	if ( ext::json::isObject( value ) && ( files & Property::KEYS ) ) ext::json::forEach( value, [&]( const limen::stl::string& key, const ext::json::Value& ) { found( key ); } );
	if ( ( files & Property::STRINGS ) && ( ext::json::isArray( value ) || ext::json::isObject( value ) ) ) ext::json::forEach( value, [&]( const ext::json::Value& member ) { filesOf( member, Property::STRINGS, found ); } );
}
size_t limen::property::shape::of( const ext::json::Value& value ) {
	if ( ext::json::isArray( value ) ) return list( value.size(), [&]( size_t i ) { return of( value[i] ); } );
	if ( !ext::json::isObject( value ) ) return value.is<bool>() ? BOOL : value.is<int64_t>( true ) ? INTEGER : value.is<double>( true ) ? FLOAT : value.is<limen::stl::string>() ? STRING : NONE;
	size_t seed = OBJECT;
	ext::json::forEach( value, [&]( const limen::stl::string& key, const ext::json::Value& member ) { limen::hash( seed, key, of( member ) ); } );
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
