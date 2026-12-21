#include <uf/engine/property/property.h>
#include <uf/engine/property/declared.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/math/hash.h>

#include <cctype>
#include <cstring>

namespace {
	// what is at a path, without making what is not there (a JSON read of a missing key makes it)
	const ext::json::Value* at( const ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path ) {
		const ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() || !v->contains( key ) ) return NULL;
			v = (const ext::json::Value*) &( (const ext::json::base_value&) *v )[key];
		}
		return v;
	}
	ext::json::Value& made( ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path ) {
		ext::json::Value* v = &json;
		for ( const auto& key : path ) {
			if ( !v->is_object() ) *v = ext::json::Value();
			v = &(*v)[key];
		}
		return *v;
	}
	// taken out, and what holds it when that leaves it empty (nothing else of its own is lost)
	void erased( ext::json::Value& json, const uf::stl::vector<uf::stl::string>& path, size_t depth = 0 ) {
		if ( !json.is_object() || depth >= path.size() || !json.contains( path[depth] ) ) return;
		auto& base = (ext::json::base_value&) json;
		if ( depth + 1 == path.size() ) { base.erase( path[depth] ); return; }
		auto& child = (ext::json::Value&) base[path[depth]];
		erased( child, path, depth + 1 );
		if ( child.is_object() && child.empty() ) base.erase( path[depth] );
	}
	bool same( const char* a, const uf::stl::string& b ) {
		if ( std::strlen( a ) != b.size() ) return false;
		for ( size_t i = 0; i < b.size(); ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}
	// a named one's number from its name (any case), or what it is when it is a number
	bool unnamed( const uf::property::Property& property, const ext::json::Value& json, ext::json::Value& out ) {
		if ( property.names.empty() || !json.is_string() ) { out = json; return true; }
		const auto name = json.get<uf::stl::string>();
		for ( const auto& n : property.names ) if ( same( n.name, name ) ) { out = n.value; return true; }
		return false;
	}
	// (with a fallback, a set's: a null is the fallback's); read where it is, not a copy of it (a list's, an object's: each level below would copy its own again)
	bool readInto( const uf::property::Property& property, void* object, const ext::json::Value& json, const void* fallback = NULL ) {
		ext::json::Value named;
		const ext::json::Value* value = &json;
		if ( !property.names.empty() && json.is_string() ) {
			if ( !unnamed( property, json, named ) ) return false;
			value = &named;
		}
		if ( fallback && property.codec->assign ) return property.codec->assign( property.in( object ), property.in( fallback ), *value );
		return property.codec->read( property.in( object ), *value );
	}
	ext::json::Value written( const uf::property::Property& property, const void* object ) {
		ext::json::Value json;
		property.codec->write( property.in( object ), json );
		if ( !property.names.empty() && json.is_number() ) {
			const int64_t value = json.get<int64_t>();
			for ( const auto& n : property.names ) if ( n.value == value ) { json = n.name; break; }
		}
		return json;
	}
}

uf::property::Property::Property( const char* name, const char* description ) : name( name ), description( description ) {
	path = uf::string::split( this->name, "." );
}
uf::property::Property& uf::property::Property::min( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["min"] = v; return *this; }
uf::property::Property& uf::property::Property::max( double v ) { if ( !values.is_object() ) values = ext::json::Value(); values["max"] = v; return *this; }
uf::property::Property& uf::property::Property::among( std::initializer_list<const char*> choices ) {
	emptyList( values );
	for ( const char* choice : choices ) values.emplace_back( uf::stl::string( choice ) );
	return *this;
}
uf::property::Property& uf::property::Property::among( const ext::json::Value& choices ) {
	values = choices;
	return *this;
}
uf::property::Property& uf::property::Property::named( std::initializer_list<uf::property::Name> list ) {
	names.assign( list.begin(), list.end() );
	emptyList( values );
	for ( const auto& n : names ) values.emplace_back( uf::stl::string( n.name ) );
	return *this;
}

bool uf::property::Property::called( const uf::stl::string& as ) const {
	if ( name == as ) return true;
	for ( const auto& older : formerly ) if ( older == as ) return true;
	return false;
}

const uf::property::Property* uf::property::Table::find( const uf::stl::string& name ) const {
	for ( const auto& property : properties ) if ( property.name == name ) return &property;
	for ( const auto& property : properties ) if ( property.called( name ) ) return &property; // (a name it was)
	return NULL;
}

void uf::property::load( const uf::property::Table& table, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		const auto* value = ::at( json, property.path );
		for ( size_t i = 0; ( !value || value->is_null() ) && i < property.formerly.size(); ++i ) value = ::at( json, uf::string::split( property.formerly[i], "." ) ); // (what an older file says it as)
		if ( !value || value->is_null() ) continue;
		if ( !changed ) { ::readInto( property, object, *value ); continue; }
		const auto was = ::written( property, object );
		if ( ::readInto( property, object, *value ) && ::written( property, object ) != was ) changed( property );
	}
}
void uf::property::save( const uf::property::Table& table, const void* object, ext::json::Value& json, bool all ) {
	for ( const auto& property : table.properties ) {
		if ( !all && isDefault( table, object, property ) ) ::erased( json, property.path );
		else ::made( json, property.path ) = ::written( property, object );
		for ( const auto& older : property.formerly ) ::erased( json, uf::string::split( older, "." ) ); // (said by its own name now)
	}
}
void uf::property::saveChanges( const uf::property::Table& table, const void* object, const void* base, ext::json::Value& json ) {
	for ( const auto& property : table.properties ) {
		if ( property.codec->equal( property.in( object ), property.in( base ) ) ) continue;
		::made( json, property.path ) = ::written( property, object );
		for ( const auto& older : property.formerly ) ::erased( json, uf::string::split( older, "." ) );
	}
}
namespace {
	// `from`'s field into the object's (a set's read of a null is the fallback's; one with none reads it as written)
	void copied( const uf::property::Property& property, void* object, const void* from ) {
		if ( property.codec->assign ) { property.codec->assign( property.in( object ), property.in( from ), ext::json::Value() ); return; }
		ext::json::Value json;
		property.codec->write( property.in( from ), json );
		property.codec->read( property.in( object ), json );
	}
}
void uf::property::reload( const uf::property::Table& table, void* object, const ext::json::Value& json, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		const auto* value = ::at( json, property.path );
		for ( size_t i = 0; ( !value || value->is_null() ) && i < property.formerly.size(); ++i ) value = ::at( json, uf::string::split( property.formerly[i], "." ) );
		const bool said = value && !value->is_null();
		if ( !said && !table.defaults ) continue;
		const auto was = changed ? ::written( property, object ) : ext::json::Value();
		if ( table.defaults ) ::copied( property, object, table.defaults ); // (what it says is read over its default: a vector's fewer are the default's rest)
		if ( said ) ::readInto( property, object, *value );
		if ( changed && ::written( property, object ) != was ) changed( property );
	}
}
void uf::property::copy( const uf::property::Table& table, void* into, const void* from, const std::function<void(const Property&)>& changed ) {
	for ( const auto& property : table.properties ) {
		if ( property.codec->equal( property.in( into ), property.in( from ) ) ) continue;
		::copied( property, into, from );
		if ( changed ) changed( property );
	}
}
uf::property::Table uf::property::under( const uf::property::Table& table, const uf::stl::string& prefix, const uf::stl::string& name ) {
	Table part;
	part.name = name;
	part.defaults = table.defaults;
	part.size = table.size;
	part.align = table.align;
	part.construct = table.construct;
	part.destroy = table.destroy;
	const auto start = prefix + ".";
	const auto past = [&]( const uf::stl::string& n ) { return n.size() > start.size() && n.compare( 0, start.size(), start ) == 0; };
	for ( const auto& property : table.properties ) {
		if ( !past( property.name ) ) continue;
		Property p = property;
		p.name = property.name.substr( start.size() );
		p.path = uf::string::split( p.name, "." );
		p.formerly.clear();
		for ( const auto& older : property.formerly ) if ( past( older ) ) p.formerly.emplace_back( older.substr( start.size() ) );
		part.properties.emplace_back( std::move( p ) );
	}
	return part;
}

uf::property::Table uf::property::prefixed( const uf::property::Table& table, const uf::stl::string& prefix, const uf::stl::string& name ) {
	Table whole = table;
	whole.name = name;
	for ( auto& property : whole.properties ) {
		property.name = prefix + "." + property.name;
		property.path = uf::string::split( property.name, "." );
		for ( auto& older : property.formerly ) older = prefix + "." + older;
	}
	return whole;
}
void uf::property::erase( ext::json::Value& json, const uf::stl::string& path ) { ::erased( json, uf::string::split( path, "." ) ); }

namespace {
	uf::stl::vector<uf::property::Binding>& bindings() { static uf::stl::vector<uf::property::Binding> list; return list; }
}
const uf::stl::vector<uf::property::Binding>& uf::property::bindings() { return ::bindings(); }
bool uf::property::read( const uf::property::Property& property, void* object, const ext::json::Value& json ) { return ::readInto( property, object, json ); }
ext::json::Value uf::property::write( const uf::property::Property& property, const void* object ) { return ::written( property, object ); }
void uf::property::bind( const uf::property::Binding& binding ) {
	for ( auto& b : ::bindings() ) if ( b.table == binding.table ) { b = binding; return; }
	::bindings().emplace_back( binding );
}
uf::stl::vector<uf::property::Bound> uf::property::of( uf::Entity& entity ) {
	uf::stl::vector<Bound> out;
	for ( const auto& b : ::bindings() ) if ( void* object = b.of( entity ) ) out.push_back( { &b, object, NULL } );
	if ( auto* declarations = uf::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) if ( values.declared ) out.push_back( { &values.declared->binding, values.object(), NULL } ); // (a script's)
	return out;
}
uf::property::Bound uf::property::find( uf::Entity& entity, const uf::stl::string& name ) {
	for ( const auto& b : ::bindings() ) {
		const auto* property = b.table->find( name );
		if ( !property ) continue;
		if ( void* object = b.of( entity ) ) return { &b, object, property };
	}
	if ( auto* declarations = uf::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) {
		if ( !values.declared ) continue;
		if ( const auto* property = values.declared->table.find( name ) ) return { &values.declared->binding, values.object(), property };
	}
	return {};
}
ext::json::Value uf::property::get( uf::Entity& entity, const uf::stl::string& name ) {
	const auto bound = uf::property::find( entity, name );
	return bound.binding ? ::written( *bound.property, bound.object ) : ext::json::Value();
}
uf::stl::string uf::property::set( uf::Entity& entity, const uf::stl::string& name, const ext::json::Value& value ) {
	const auto bound = uf::property::find( entity, name );
	if ( !bound.binding ) return FMT_FORMAT( "it has no {}", name );
	const Property* which = NULL;
	const auto why = uf::property::set( *bound.binding->table, bound.object, name, value, &which );
	if ( why.empty() && which && bound.binding->changed ) bound.binding->changed( entity, *which );
	return why;
}
bool uf::property::isDefault( const uf::property::Table& table, const void* object, const uf::property::Property& property ) {
	return table.defaults && property.codec->equal( property.in( object ), property.in( table.defaults ) );
}
ext::json::Value uf::property::fallback( const uf::property::Table& table, const uf::property::Property& property ) {
	return table.defaults ? ::written( property, table.defaults ) : ext::json::Value();
}
ext::json::Value uf::property::get( const uf::property::Table& table, const void* object, const uf::stl::string& name ) {
	const auto* property = table.find( name );
	return property ? ::written( *property, object ) : ext::json::Value();
}
uf::stl::string uf::property::set( const uf::property::Table& table, void* object, const uf::stl::string& name, const ext::json::Value& value, const uf::property::Property** which ) {
	if ( which ) *which = NULL;
	const auto* property = table.find( name );
	if ( !property ) return FMT_FORMAT( "{} has no {}", table.name, name );
	// what it may be: one of its values (by name), or a number within its range (a null: its default)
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

void uf::property::bytes::put( uf::stl::writer& w, const ext::json::Value& json ) {
	uf::stl::string encoded;
	ext::json::EncodingSettings settings;
	settings.encoding = "msgpack";
	ext::json::encode( json, encoded, settings );
	w.string( encoded );
}
bool uf::property::bytes::get( uf::stl::reader& r, ext::json::Value& json ) {
	const auto encoded = r.string();
	if ( !r.ok() ) return false;
	ext::json::DecodingSettings settings;
	settings.encoding = "msgpack";
	json = ext::json::Value();
	if ( !encoded.empty() ) ext::json::decode( json, encoded, settings );
	return true;
}
// each one that is not its default: its name's hash, its bytes' length (a varint), its bytes, written from their own start (what a float pads to is the
// same wherever they are put: its reader's window starts there too)
void uf::property::packAll( const uf::property::Table& table, const void* object, uf::stl::writer& w ) {
	size_t said = 0;
	for ( const auto& property : table.properties ) if ( !isDefault( table, object, property ) ) ++said;
	w.varint( said );
	uf::stl::writer part;
	for ( const auto& property : table.properties ) {
		if ( isDefault( table, object, property ) ) continue;
		part.clear();
		property.codec->pack( property.in( object ), part );
		w.u32( uf::algo::fnv1a<uint32_t>( property.name ) );
		w.varint( part.size() );
		w.bytes( part.data().data(), part.size() );
	}
}
bool uf::property::unpackAll( const uf::property::Table& table, void* object, uf::stl::reader& r ) {
	if ( table.defaults ) uf::property::copy( table, object, table.defaults ); // (what is not said is its default, whatever it was)
	const size_t count = (size_t) r.varint();
	const size_t size = table.properties.size();
	size_t next = 0; // (looked for from the one after the last: they are written in its order)
	for ( size_t i = 0; i < count && r.ok(); ++i ) {
		const uint32_t hash = r.u32();
		const size_t length = (size_t) r.varint();
		if ( !r.ok() || length > r.remaining() ) return false;
		auto inside = r.window( length );
		for ( size_t k = 0; k < size; ++k ) {
			const auto& property = table.properties[( next + k ) % size];
			if ( uf::algo::fnv1a<uint32_t>( property.name ) != hash ) continue;
			if ( !property.codec->unpack( property.in( object ), inside ) ) return false;
			next = ( next + k + 1 ) % size;
			break;
		}
	}
	return r.ok();
}
