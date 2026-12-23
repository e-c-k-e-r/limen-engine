#pragma once

#include <limen/config.h>

#if defined(LIMEN_JSON_USE_NLOHMANN) && LIMEN_JSON_USE_NLOHMANN
	#include "nlohmann.h"
#else
	#error "JSON implementation not defined"
#endif

#if LIMEN_USE_TOML
	#include <limen/ext/toml/toml.h>
#endif

namespace ext {
	namespace json {
		extern limen::stl::string PREFERRED_COMPRESSION;
		extern limen::stl::string PREFERRED_ENCODING;

		struct LIMEN_API EncodingSettings {
			limen::stl::string encoding = ""; // auto-assume re-encoding scheme
			limen::stl::string compression = ""; // auto-assume compression scheme
			bool pretty = false;
		};
		struct LIMEN_API DecodingSettings {
			limen::stl::string encoding = "";
		};

		// `delta` put over `into`, member by member: an object into an object, the rest (an array too) replaced by delta's
		void LIMEN_API overlay( ext::json::Value& into, const ext::json::Value& delta );

		template<typename T> T& encode( const ext::json::Value& json, T& output, const ext::json::EncodingSettings& settings = {} );
		template<typename T> ext::json::Value& decode( ext::json::Value& json, const T& input, const DecodingSettings& settings = {} );
		// the document `input` holds; null, logged, when it is not one
		template<typename T> ext::json::Value decode( const T& input, const DecodingSettings& settings = {} ) { ext::json::Value json; ext::json::decode( json, input, settings ); return json; }

		limen::stl::string LIMEN_API encode( const ext::json::Value& json, const ext::json::EncodingSettings& settings = {} );

		// a document from a file: its encoding by its extension (under a .gz or .lz4), a pack's entry by its table; false, logged, if unread
		bool LIMEN_API read( const limen::stl::string& uri, ext::json::Value& json, const limen::stl::string& hash = "" );
		// a document to a file in `settings`' encoding and compression (a .json name takes the encoding's extension); false, logged, if unwritten
		bool LIMEN_API write( const limen::stl::string& uri, const ext::json::Value& json, const ext::json::EncodingSettings& settings = {} );
		// the member at a dotted path ("a.b.c"), made if missing
		ext::json::Value& LIMEN_API path( ext::json::Value& json, const limen::stl::string& path );
	}
}

#include "json.inl"