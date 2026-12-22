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

#if LIMEN_ENV_DREAMCAST
	#define JSON_NO_IO
#endif

namespace ext {
	namespace json {
		extern limen::stl::string PREFERRED_COMPRESSION;
		extern limen::stl::string PREFERRED_ENCODING;

		struct LIMEN_API EncodingSettings {
			limen::stl::string encoding = ""; // auto-assume re-encoding scheme
			limen::stl::string compression = ""; // auto-assume compression scheme
			bool pretty = false;
			bool quantize = false;
			uint8_t precision = 0;
		};
		struct LIMEN_API DecodingSettings {
			limen::stl::string encoding = "";
		};

		// `delta` put over `into`, member by member: an object into an object, the rest (an array too) replaced by delta's
		void LIMEN_API overlay( ext::json::Value& into, const ext::json::Value& delta );

		// cares not about breaking
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(ext::json::Value&)>& function );
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(size_t, ext::json::Value&)>& function );
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(const limen::stl::string&, ext::json::Value&)>& function );

		// handles breaks
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(ext::json::Value&, bool&)>& function );
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(size_t, ext::json::Value&, bool&)>& function );
		void LIMEN_API forEach( ext::json::Value& json, const std::function<void(const limen::stl::string&, ext::json::Value&, bool&)>& function );

		// const
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(const ext::json::Value&)>& function );
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(const ext::json::Value&, bool&)>& function );
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(size_t, const ext::json::Value&)>& function );
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(const limen::stl::string&, const ext::json::Value&)>& function );
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(size_t, const ext::json::Value&, bool&)>& function );
		void LIMEN_API forEach( const ext::json::Value& json, const std::function<void(const limen::stl::string&, const ext::json::Value&, bool&)>& function );

		template<typename T> limen::stl::vector<T> vector( const ext::json::Value& value );

		ext::json::Value LIMEN_API reencode( const ext::json::Value& json, const ext::json::EncodingSettings& settings );
		ext::json::Value& LIMEN_API reencode( ext::json::Value& json, const ext::json::EncodingSettings& settings );

		template<typename T> T& encode( const ext::json::Value& json, T& output, const ext::json::EncodingSettings& settings = {} );
		template<typename T> ext::json::Value& decode( ext::json::Value& json, const T& input, const DecodingSettings& settings = {} );
		
		limen::stl::string LIMEN_API encode( const ext::json::Value& json, const ext::json::EncodingSettings& settings = {} );

	/*
		limen::stl::string& LIMEN_API encode( const ext::json::Value& json, limen::stl::string&, const ext::json::EncodingSettings& settings = {} );
		limen::stl::vector<uint8_t>& LIMEN_API encode( const ext::json::Value& json, limen::stl::vector<uint8_t>&, const ext::json::EncodingSettings& settings = {} );

		ext::json::Value& LIMEN_API decode( ext::json::Value& json, const limen::stl::string& str, const DecodingSettings& = {} );
		ext::json::Value& LIMEN_API decode( ext::json::Value& json, const limen::stl::vector<uint8_t>& str, const DecodingSettings& = {} );
	*/

	}
}

#include "json.inl"