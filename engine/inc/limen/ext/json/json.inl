// JSON, MessagePack (packs' JSON), and on the PC BSON, CBOR, UBJSON and BJData
template<typename T>
T& ext::json::encode( const ext::json::Value& json, T& output, const ext::json::EncodingSettings& settings ) {
#define LIMEN_JSON_PARSE_ENCODING(ENC)\
	if ( settings.encoding == #ENC ) {\
		auto buffer = ext::json::Value::to_ ## ENC( json );\
		output = T( buffer.begin(), buffer.end() );\
}

	if ( settings.encoding == ""  || settings.encoding == "json" ) {
		output = settings.pretty ? json.dump(1, '\t') : json.dump();
	}
	else LIMEN_JSON_PARSE_ENCODING(msgpack)
#if !LIMEN_ENV_DREAMCAST
	else LIMEN_JSON_PARSE_ENCODING(bson)
	else LIMEN_JSON_PARSE_ENCODING(cbor)
	else LIMEN_JSON_PARSE_ENCODING(ubjson)
	else LIMEN_JSON_PARSE_ENCODING(bjdata)
#endif
#if LIMEN_USE_TOML
	else if ( settings.encoding == "toml" ) {
		limen::stl::string buffer = ext::toml::fromJson( json.dump() );
		output = T( buffer.begin(), buffer.end() );
	}
#endif
	else {
		// should probably default to json, not my problem
		LIMEN_MSG_ERROR("invalid encoding requested: {}", settings.encoding);
	}
	return output;
#undef LIMEN_JSON_PARSE_ENCODING
}
template<typename T>
ext::json::Value& ext::json::decode( ext::json::Value& json, const T& input, const DecodingSettings& settings ) {
#define LIMEN_JSON_PARSE_ENCODING(ENC)\
	if ( settings.encoding == #ENC ) {\
		json = ext::json::Value::from_ ## ENC(input, strict, exceptions);\
	}

	ext::json::parsed();
	constexpr bool comments = true;
	constexpr bool strict = true;
	// (without exceptions, one thrown is an abort: input that is not its encoding parses to a discarded value instead, logged below)
	constexpr bool exceptions = LIMEN_EXCEPTIONS;
#if LIMEN_EXCEPTIONS
	try {
#endif
		if ( settings.encoding == "" || settings.encoding == "json" ) {
			json = ext::json::Value::parse(input, nullptr, exceptions, comments);
		}
		else LIMEN_JSON_PARSE_ENCODING(msgpack)
	#if !LIMEN_ENV_DREAMCAST
		else LIMEN_JSON_PARSE_ENCODING(bson)
		else LIMEN_JSON_PARSE_ENCODING(cbor)
		else LIMEN_JSON_PARSE_ENCODING(ubjson)
		else LIMEN_JSON_PARSE_ENCODING(bjdata)
	#endif
#if LIMEN_USE_TOML
		else if ( settings.encoding == "toml" ) {
			T parsed = ext::toml::toJson( input );
			json = ext::json::Value::parse(parsed, nullptr, exceptions, comments);
		}
#endif
		else {
			// should probably default to json, not my problem
			LIMEN_MSG_ERROR("invalid encoding requested: {}", settings.encoding);
		}
#if LIMEN_EXCEPTIONS
	} catch ( ext::json::Value::parse_error& e ) {
		LIMEN_MSG_ERROR("JSON error: {}", e.what());
	}
#endif
	if ( json.is_discarded() ) {
		LIMEN_MSG_ERROR( "JSON error: not {} (what was read is not what its encoding says)", settings.encoding.empty() ? limen::stl::string( "json" ) : settings.encoding );
		json = nullptr;
	}
	return json;

#undef LIMEN_JSON_PARSE_ENCODING
}
