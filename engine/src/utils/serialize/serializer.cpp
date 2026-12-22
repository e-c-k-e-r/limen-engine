#include <limen/utils/serialize/serializer.h>
#include <limen/utils/string/string.h>
#include <limen/utils/string/ext.h>

#include <limen/ext/zlib/zlib.h>

#include <sstream>
#include <fstream>
#include <functional>

#define LIMEN_SERIALIZER_IMPLICIT_LOAD 1
#if LIMEN_ENV_DREAMCAST
#define LIMEN_SERIALIZER_AUTO_CONVERT 0
#else
#define LIMEN_SERIALIZER_AUTO_CONVERT 1
#endif

// limen::Serializer::Serializer() {}
limen::Serializer::Serializer( const limen::stl::string& str ) {
	this->deserialize(str);
}
limen::Serializer::Serializer( const ext::json::Value& json ) {
	*this = json;
}
limen::Serializer::Serializer( const ext::json::base_value& json ) {
	*this = json;
}
limen::Serializer::output_t limen::Serializer::serialize( const ext::json::EncodingSettings& settings ) const {
	return ext::json::encode( *this, settings );
}

limen::stl::string limen::Serializer::resolveFilename( const limen::stl::string& filename, bool compareTimes ) {
	return resolveFilename( filename, ext::json::EncodingSettings{
		.encoding = ext::json::PREFERRED_ENCODING,
		.compression = ext::json::PREFERRED_COMPRESSION,
	}, compareTimes );
}
limen::stl::string limen::Serializer::resolveFilename( const limen::stl::string& filename, const ext::json::EncodingSettings& settings, bool compareTimes ) {
	limen::stl::string _filename = filename;

	if ( settings.encoding != "" && settings.encoding != "json" ) {
		if ( limen::io::extension( _filename ) == "json" ) {
			_filename = limen::io::replace_extension( _filename, settings.encoding );
		}
	}
	if ( settings.compression != "" ) {
		_filename = _filename + "." + settings.compression;
	}
	if ( !compareTimes ) return _filename;

	limen::stl::string cache_filename = _filename;
#if !LIMEN_CONVERSION_TO_CACHE
	if ( !limen::vfs::isPhysical( filename ) )
#endif
		cache_filename = "cache://" + _filename;

	if ( limen::io::exists( cache_filename ) ) {
		bool should = !limen::io::exists( filename );
		if ( !should ) should = limen::io::mtime( cache_filename ) >= limen::io::mtime( filename );
		if ( should ) return cache_filename;
	}

	if ( limen::io::exists( _filename ) ) {
		bool should = !limen::io::exists( filename );
		if ( !should ) should = limen::io::mtime( _filename ) >= limen::io::mtime( filename );
		if ( should ) return _filename;
	}
	return filename;
}

bool limen::Serializer::readFromFile( const limen::stl::string& filename, const limen::stl::string& hash ) {
#if LIMEN_SERIALIZER_IMPLICIT_LOAD
	if ( limen::io::extension( filename ) == "json" ) {
		limen::stl::string _filename = resolveFilename( filename );
		if ( _filename != filename ) return readFromFile( _filename, hash );
	}
#endif
	bool exists = limen::io::exists( filename );
	if ( !exists ) {
		LIMEN_MSG_ERROR("Failed to read JSON file {}: does not exist", filename);
		return false;
	}
	auto buffer = limen::io::readAsBuffer( filename, hash );
	if ( buffer.empty() ) {
		LIMEN_MSG_ERROR("Failed to read JSON file {}: empty file or hash mismatch", filename);
		return false;
	}

	ext::json::DecodingSettings settings;
	limen::stl::string ext = limen::io::extension( filename );

	if ( ext == "gz" || ext == "lz4" ) {
		ext = limen::io::extension( limen::io::remove_extension( filename ) );
	}

	if ( ext == "bson" ) settings.encoding = "bson";
	else if ( ext == "cbor" ) settings.encoding = "cbor";
	else if ( ext == "msgpack" ) settings.encoding = "msgpack";
	else if ( ext == "ubjson" ) settings.encoding = "ubjson";
	else if ( ext == "bjdata" ) settings.encoding = "bjdata";
	else if ( ext == "toml" ) settings.encoding = "toml";
	else if ( ext == "json" ) settings.encoding = "json";
	else LIMEN_MSG_DEBUG_IN(Asset, "invalid encoding filetype requested: {}", filename );
	// (a pack's entry is encoded per its table, whatever its name; it is what is shipped, so it is not converted)
	const limen::stl::string stored = limen::vfs::format( filename );
	if ( !stored.empty() ) settings.encoding = stored;

	this->deserialize( buffer, settings );

#if LIMEN_SERIALIZER_AUTO_CONVERT
	if ( stored.empty() && ( ext == "json" || ext == "toml" ) ) {
		// auto convert read file to preferred filetype
		if ( ext::json::PREFERRED_COMPRESSION != "" || (ext::json::PREFERRED_ENCODING != "" && ext::json::PREFERRED_ENCODING != "json") ) {
			ext::json::EncodingSettings _settings;
			_settings.encoding = ext::json::PREFERRED_ENCODING;
			_settings.compression = ext::json::PREFERRED_COMPRESSION;
			limen::stl::string _filename = filename;

			if ( ext::json::PREFERRED_ENCODING != "" && ext::json::PREFERRED_ENCODING != "json" ) {
				_settings.encoding = ext::json::PREFERRED_ENCODING;
				if ( limen::io::extension(_filename) == "json" ) {
					_filename = limen::io::replace_extension( _filename, ext::json::PREFERRED_ENCODING );
				}
			}
			if ( ext::json::PREFERRED_COMPRESSION != "" ) {
				_settings.compression = ext::json::PREFERRED_COMPRESSION;
				_filename = _filename + "." + ext::json::PREFERRED_COMPRESSION;
			}

		#if !LIMEN_CONVERSION_TO_CACHE
			if ( !limen::vfs::isPhysical( filename ) ) _filename = "cache://" + _filename;
		#else
			_filename = "cache://" + _filename;
		#endif

			bool should = !limen::io::exists( _filename );
			if ( !should ) should = limen::io::mtime( _filename ) < limen::io::mtime( filename );
			if ( should ) {
				writeToFile( _filename, _settings );
			}
		}
	}
#endif

	return true;
}
bool limen::Serializer::writeToFile( const limen::stl::string& filename, const ext::json::EncodingSettings& settings ) const {
	limen::stl::string output = filename;

	if ( settings.encoding != "" && settings.encoding != "json" ) {
		output = limen::string::replace( output, ".json", "." + settings.encoding, false );
	}

	if ( settings.compression != "" && limen::io::extension(output) != settings.compression ) {
		output += "." + settings.compression;
	}

	limen::stl::string buffer = this->serialize( settings );
	size_t written = limen::io::write( output, buffer.data(), buffer.size() );

#if LIMEN_SERIALIZER_AUTO_CONVERT
	if ( limen::io::extension(output) == "json" && settings.compression != ext::json::PREFERRED_COMPRESSION ) {
		limen::stl::string _filename = output;
		auto _settings = settings;

		if ( ext::json::PREFERRED_ENCODING != "" && ext::json::PREFERRED_ENCODING != "json" ) {
			_settings.encoding = ext::json::PREFERRED_ENCODING;
		}
		if ( ext::json::PREFERRED_COMPRESSION != "" ) {
			_settings.compression = ext::json::PREFERRED_COMPRESSION;
		}
		writeToFile( _filename, _settings );
	}
#endif

	if ( !written ) LIMEN_MSG_ERROR("Failed to write JSON file: {}", output);
	return written;
}

void limen::Serializer::merge( const limen::Serializer& other, bool priority ) {
	if ( !ext::json::isObject( *this ) || !ext::json::isObject( other ) ) return;

	std::function<void(ext::json::Value&, const ext::json::Value&)> update = [&]( ext::json::Value& a, const ext::json::Value& b ) {
		if ( !ext::json::isObject( b ) ) return;
		auto keys = ext::json::keys( b );
			for ( auto key : keys ) {
			if( ext::json::isObject(a[key]) && ext::json::isObject(b[key]) ) {
				update(a[key], b[key]);
			}
			if ( !priority )
				a[key] = b[key];
		}
	};

	update(*this, other);
}

// only updates if this[key] == null
void limen::Serializer::import( const limen::Serializer& other ) {
	if ( !ext::json::isObject( *this ) || !ext::json::isObject( other ) ) return;
	std::function<void(ext::json::Value&, const ext::json::Value&)> update = [&]( ext::json::Value& a, const ext::json::Value& b ) {
		// doesn't exist, just copy it
		if ( ext::json::isNull( a ) && !ext::json::isNull( b ) ) {
			a = b;
		// exists, iterate through children
		} else if ( ext::json::isObject( a ) && ext::json::isObject( b ) ) {
			auto keys = ext::json::keys( b );
			for ( auto key : keys )
				update(a[key], b[key]);
		}
	};
	update(*this, other);
}
ext::json::Value& limen::Serializer::path( const limen::stl::string& path ) {
	auto keys = limen::string::split(path, ".");
	ext::json::Value* traversal = this;
	for ( auto& key : keys ) {
		traversal = &((*traversal)[key]);
	}
	return *traversal;
}

limen::Serializer::operator Serializer::output_t() const {
	return this->serialize();
}

limen::Serializer& limen::Serializer::operator=( const limen::stl::string& str ) {
	this->deserialize(str);
	return *this;
}
limen::Serializer& limen::Serializer::operator=( const ext::json::Value& json ) {
	ext::json::Value::operator=(json);
	return *this;
}
limen::Serializer& limen::Serializer::operator=( const ext::json::base_value& json ) {
	ext::json::Value::operator=(json);
	return *this;
}
limen::Serializer& limen::Serializer::operator<<( const limen::stl::string& str ) {
	this->deserialize(str);
	return *this;
}
limen::Serializer& limen::Serializer::operator>>( limen::stl::string& str ) {
	str = this->serialize();
	return *this;
}
const limen::Serializer& limen::Serializer::operator>>( limen::stl::string& str ) const {
	str = this->serialize();
	return *this;
}