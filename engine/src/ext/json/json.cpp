#include <limen/ext/json/json.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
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

ext::json::Value& ext::json::reserve( ext::json::Value& value, size_t size ) {
	if ( !ext::json::isArray( value ) ) value = ext::json::array();
	value.reserve(size);
	return value;
}

void ext::json::overlay( ext::json::Value& into, const ext::json::Value& delta ) {
	if ( !ext::json::isObject( delta ) ) return;
	if ( !ext::json::isObject( into ) ) into = ext::json::object();
	for ( const auto& [ key, value ] : delta.items() ) {
		auto& at = into[key];
		if ( ext::json::isObject( value ) && ext::json::isObject( at ) ) ext::json::overlay( at, value );
		else at = value;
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

namespace {
	// a file's encoding by its extension, under a .gz or .lz4; "" (JSON) for one that names none
	limen::stl::string encodingOf( const limen::stl::string& uri ) {
		auto extension = limen::io::extension( uri );
		if ( extension == "gz" || extension == "lz4" ) extension = limen::io::extension( limen::io::remove_extension( uri ) );
		for ( const char* known : { "json", "msgpack", "bson", "cbor", "ubjson", "bjdata", "toml" } ) if ( extension == known ) return extension;
		return "";
	}
#if LIMEN_IMPLICIT_CACHE
	// a JSON file's copy in the preferred encoding and compression, in cache:// or beside it, when it is not older than the file
	limen::stl::string cachedOf( const limen::stl::string& uri ) {
		limen::stl::string preferred = uri;
		if ( ext::json::PREFERRED_ENCODING != "" && ext::json::PREFERRED_ENCODING != "json" && limen::io::extension( preferred ) == "json" ) preferred = limen::io::replace_extension( preferred, ext::json::PREFERRED_ENCODING );
		if ( ext::json::PREFERRED_COMPRESSION != "" ) preferred += "." + ext::json::PREFERRED_COMPRESSION;
		const auto fresh = [&]( const limen::stl::string& copy ) { return limen::io::exists( copy ) && ( !limen::io::exists( uri ) || limen::io::mtime( copy ) >= limen::io::mtime( uri ) ); };
	#if !LIMEN_CONVERSION_TO_CACHE
		const auto cached = limen::vfs::isPhysical( uri ) ? preferred : "cache://" + preferred;
	#else
		const auto cached = "cache://" + preferred;
	#endif
		if ( fresh( cached ) ) return cached;
		if ( fresh( preferred ) ) return preferred;
		return uri;
	}
	// writes that copy when it is older than the file (the PC's; the Dreamcast only reads what its disc was staged with)
	void cache( const limen::stl::string& uri, const ext::json::Value& json ) {
	#if !LIMEN_ENV_DREAMCAST
		if ( ext::json::PREFERRED_COMPRESSION == "" && ( ext::json::PREFERRED_ENCODING == "" || ext::json::PREFERRED_ENCODING == "json" ) ) return;
		ext::json::EncodingSettings settings{ .encoding = ext::json::PREFERRED_ENCODING, .compression = ext::json::PREFERRED_COMPRESSION };
		limen::stl::string copy = uri;
		if ( settings.encoding != "" && settings.encoding != "json" && limen::io::extension( copy ) == "json" ) copy = limen::io::replace_extension( copy, settings.encoding );
		if ( settings.compression != "" ) copy += "." + settings.compression;
	#if !LIMEN_CONVERSION_TO_CACHE
		if ( !limen::vfs::isPhysical( uri ) ) copy = "cache://" + copy;
	#else
		copy = "cache://" + copy;
	#endif
		if ( !limen::io::exists( copy ) || limen::io::mtime( copy ) < limen::io::mtime( uri ) ) ext::json::write( copy, json, settings );
	#endif
	}
#endif
}

bool ext::json::read( const limen::stl::string& uri, ext::json::Value& json, const limen::stl::string& hash ) {
#if LIMEN_IMPLICIT_CACHE
	if ( limen::io::extension( uri ) == "json" ) if ( const auto cached = ::cachedOf( uri ); cached != uri ) return ext::json::read( cached, json, hash );
#endif
	if ( !limen::io::exists( uri ) ) {
		LIMEN_MSG_ERROR( "Failed to read JSON file {}: does not exist", uri );
		return false;
	}
	const auto buffer = limen::io::readAsBuffer( uri, hash );
	if ( buffer.empty() ) {
		LIMEN_MSG_ERROR( "Failed to read JSON file {}: empty file or hash mismatch", uri );
		return false;
	}
	ext::json::DecodingSettings settings{ .encoding = ::encodingOf( uri ) };
	if ( settings.encoding.empty() ) LIMEN_MSG_DEBUG_IN( Asset, "invalid encoding filetype requested: {}", uri );
	// (a pack's entry is encoded per its table, whatever its name; it is what is shipped, so it is not converted)
	const limen::stl::string stored = limen::vfs::format( uri );
	if ( !stored.empty() ) settings.encoding = stored;
	ext::json::decode( json, buffer, settings );
#if LIMEN_IMPLICIT_CACHE
	if ( stored.empty() && ( settings.encoding == "json" || settings.encoding == "toml" ) ) ::cache( uri, json );
#endif
	return true;
}
bool ext::json::write( const limen::stl::string& uri, const ext::json::Value& json, const ext::json::EncodingSettings& settings ) {
	limen::stl::string output = uri;
	if ( settings.encoding != "" && settings.encoding != "json" ) output = limen::string::replace( output, ".json", "." + settings.encoding, false );
	if ( settings.compression != "" && limen::io::extension( output ) != settings.compression ) output += "." + settings.compression;
	const auto buffer = ext::json::encode( json, settings );
	const size_t written = limen::io::write( output, buffer.data(), buffer.size() );
#if LIMEN_IMPLICIT_CACHE && !LIMEN_ENV_DREAMCAST
	// a JSON file written also in the preferred encoding and compression, beside it
	if ( limen::io::extension( output ) == "json" && settings.compression != ext::json::PREFERRED_COMPRESSION ) {
		auto preferred = settings;
		if ( ext::json::PREFERRED_ENCODING != "" && ext::json::PREFERRED_ENCODING != "json" ) preferred.encoding = ext::json::PREFERRED_ENCODING;
		if ( ext::json::PREFERRED_COMPRESSION != "" ) preferred.compression = ext::json::PREFERRED_COMPRESSION;
		ext::json::write( output, json, preferred );
	}
#endif
	if ( !written ) LIMEN_MSG_ERROR( "Failed to write JSON file: {}", output );
	return written;
}
ext::json::Value& ext::json::path( ext::json::Value& json, const limen::stl::string& path ) {
	ext::json::Value* at = &json;
	for ( const auto& key : limen::string::split( path, "." ) ) at = &(*at)[key];
	return *at;
}
