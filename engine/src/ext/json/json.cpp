#include <limen/ext/json/json.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/string/ext.h>
#include <iomanip>
#include <atomic>

namespace {
#if LIMEN_ENV_DREAMCAST
	size_t allocations = 0, parses = 0; // (no atomic add on the SH4: one lost to another thread's still leaves a count)
#else
	std::atomic<size_t> allocations = 0, parses = 0;
#endif
}
void ext::json::allocated() { ++::allocations; }
void ext::json::parsed() { ++::parses; }
ext::json::Built ext::json::built() { return { ::allocations, ::parses }; }

limen::stl::string ext::json::PREFERRED_COMPRESSION = "";
limen::stl::string ext::json::PREFERRED_ENCODING = "json";

ext::json::Value& ext::json::Value::operator=( const limen::Serializer& json ) {
	return *this = (const ext::json::Value&) json;
}

ext::json::Value& ext::json::Value::operator=( const ext::json::Value& json ) {
	ext::json::base_value::operator=( (const ext::json::base_value&) json );
	return *this;
}

ext::json::Value& ext::json::Value::emplace_back( const ext::json::Value& json ) {
	return (ext::json::Value&) ext::json::base_value::emplace_back( (const ext::json::base_value&) json );
}
ext::json::Value& ext::json::Value::emplace_back( const limen::Serializer& json ) {
	return (ext::json::Value&) ext::json::base_value::emplace_back( (const ext::json::base_value&) json );
}

ext::json::Value& ext::json::reserve( ext::json::Value& value, size_t size ) {
	if ( !ext::json::isArray( value ) ) value = ext::json::array();
	value.reserve(size);
	return value;
}

ext::json::Value& ext::json::Value::reserve( size_t n ) {
	auto* ptr = this->get_ptr<ext::json::base_value::array_t*>();
	if ( ptr ) ptr->reserve(n);
	return *this;
}

void ext::json::overlay( ext::json::Value& into, const ext::json::Value& delta ) {
	if ( !ext::json::isObject( delta ) ) return;
	if ( !ext::json::isObject( into ) ) into = ext::json::object();
	ext::json::forEach( delta, [&]( const limen::stl::string& key, const ext::json::Value& value ) {
		auto& at = into[key];
		if ( ext::json::isObject( value ) && ext::json::isObject( at ) ) ext::json::overlay( at, value );
		else at = value;
	});
}

void ext::json::forEach( ext::json::Value& json, const std::function<void(ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) || ext::json::isObject(json) );
//	for ( auto it = json.begin(); it != json.end(); ++it ) { auto& v = *it;
	for ( auto& v : json ) {
		function( (ext::json::Value&) v );
	}
}
void ext::json::forEach( ext::json::Value& json, const std::function<void(size_t, ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) );
	for ( size_t i = 0; i < json.size(); ++i ) {
		function( i, (ext::json::Value&) json[i] );
	}
}
void ext::json::forEach( ext::json::Value& json, const std::function<void(const limen::stl::string&, ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isObject(json) );
	for ( auto it = json.begin(); it != json.end(); ++it ) {
		function( it.key(), (ext::json::Value&) *it );
	}
}
void ext::json::forEach( ext::json::Value& json, const std::function<void(ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) || ext::json::isObject(json) );
//	for ( auto it = json.begin(); it != json.end(); ++it ) { auto& v = *it;
	for ( auto& v : json ) {
		bool breaks = false;
		function( (ext::json::Value&) v, breaks );
		if ( breaks ) break;
	}
}
void ext::json::forEach( ext::json::Value& json, const std::function<void(size_t, ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) );
	for ( size_t i = 0; i < json.size(); ++i ) {
		bool breaks = false;
		function( i, (ext::json::Value&) json[i], breaks );
		if ( breaks ) break;
	}
}
void ext::json::forEach( ext::json::Value& json, const std::function<void(const limen::stl::string&, ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isObject(json) );
	for ( auto it = json.begin(); it != json.end(); ++it ) {
		bool breaks = false;
		function( it.key(), (ext::json::Value&) *it, breaks );
		if ( breaks ) break;
	}
}

void ext::json::forEach( const ext::json::Value& json, const std::function<void(size_t, const ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) );
	for ( size_t i = 0; i < json.size(); ++i ) {
		function( i, (const ext::json::Value&) json[i] );
	}
}
void ext::json::forEach( const ext::json::Value& json, const std::function<void(const limen::stl::string&, const ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isObject(json) );
	for ( auto it = json.begin(); it != json.end(); ++it ) {
		function( it.key(), (const ext::json::Value&) *it );
	}
}
void ext::json::forEach( const ext::json::Value& json, const std::function<void(size_t, const ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) );
	for ( size_t i = 0; i < json.size(); ++i ) {
		bool breaks = false;
		function( i, (const ext::json::Value&) json[i], breaks );
		if ( breaks ) break;
	}
}
void ext::json::forEach( const ext::json::Value& json, const std::function<void(const limen::stl::string&, const ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isObject(json) );
	for ( auto it = json.begin(); it != json.end(); ++it ) {
		bool breaks = false;
		function( it.key(), (const ext::json::Value&) *it, breaks );
		if ( breaks ) break;
	}
}
void ext::json::forEach( const ext::json::Value& json, const std::function<void(const ext::json::Value&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) || ext::json::isObject(json) );
//	for ( auto it = json.begin(); it != json.end(); ++it ) { auto& v = *it;
	for ( auto& v : json ) {
		function( (const ext::json::Value&) v );
	}
}
void ext::json::forEach( const ext::json::Value& json, const std::function<void(const ext::json::Value&, bool&)>& function ) {
//	LIMEN_ASSERT_SAFE( ext::json::isArray(json) || ext::json::isObject(json) );
//	for ( auto it = json.begin(); it != json.end(); ++it ) { auto& v = *it;
	for ( auto& v : json ) {
		bool breaks = false;
		function( (const ext::json::Value&) v, breaks );
		if ( breaks ) break;
	}
}

limen::stl::vector<limen::stl::string> ext::json::keys( const ext::json::Value& v ) {
	limen::stl::vector<limen::stl::string> keys;
	if ( !ext::json::isObject( v ) ) return keys;
	for ( auto it = v.begin(); it != v.end(); ++it ) {
		keys.emplace_back(it.key());
	}
	return keys;
}

limen::stl::string ext::json::encode( const ext::json::Value& json, const ext::json::EncodingSettings& settings ) {
	limen::stl::string output;
	encode( json, output, settings );
	return output;
}

ext::json::Value ext::json::reencode( const ext::json::Value& _x, const EncodingSettings& settings ) {
	if ( settings.precision == 0 ) return _x;
	ext::json::Value x = _x;
	if ( x.is<float>(true) ) {
		limen::stl::stringstream str;
		str << std::setprecision(settings.precision) << x.as<float>();
	//	ext::json::decode( x, str.str() );
		ext::json::parsed();
		x = nlohmann::json::parse(str);
	} else if ( ext::json::isObject( x ) || ext::json::isArray( x ) ) {
		ext::json::forEach( x, [&]( ext::json::Value& v ){ ext::json::reencode( v, settings ); } );
	}
	return x;
}
ext::json::Value& ext::json::reencode( ext::json::Value& x, const EncodingSettings& settings ) {
	if ( settings.precision == 0 ) return x;
	if ( x.is<float>(true) ) {
		limen::stl::stringstream str;
		str << std::setprecision(settings.precision) << x.as<float>();
	//	ext::json::decode( x, str.str() );
		ext::json::parsed();
		x = nlohmann::json::parse(str);
	} else if ( ext::json::isObject( x ) || ext::json::isArray( x ) ) {
		ext::json::forEach( x, [&]( ext::json::Value& v ){ ext::json::reencode( v, settings ); } );
	}
	return x;
}
