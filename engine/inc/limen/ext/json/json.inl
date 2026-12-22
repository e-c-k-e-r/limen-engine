template<typename T>
limen::stl::vector<T> ext::json::vector( const ext::json::Value& value ) {
	limen::stl::vector<T> res;
	res.reserve( value.size() );
	ext::json::forEach( value, [&]( const ext::json::Value& value ){
		res.emplace_back( value.as<T>() );
	});
	return res;
}

template<typename T>
T& ext::json::encode( const ext::json::Value& json, T& output, const ext::json::EncodingSettings& settings ) {
//	ext::json::Value json = ext::json::reencode( _json, settings );

#define LIMEN_JSON_PARSE_ENCODING(ENC)\
	if ( settings.encoding == #ENC ) {\
		auto buffer = nlohmann::json::to_ ## ENC( (const ext::json::base_value&) (json) );\
		output = T( buffer.begin(), buffer.end() );\
}

	if ( settings.encoding == ""  || settings.encoding == "json" ) {
		output = settings.pretty ? json.dump(1, '\t') : json.dump();
	}
	else LIMEN_JSON_PARSE_ENCODING(bson)
	else LIMEN_JSON_PARSE_ENCODING(cbor)
	else LIMEN_JSON_PARSE_ENCODING(msgpack)
	else LIMEN_JSON_PARSE_ENCODING(ubjson)
	else LIMEN_JSON_PARSE_ENCODING(bjdata)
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
		json = nlohmann::json::from_ ## ENC(input, strict, exceptions);\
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
			json = nlohmann::json::parse(input, nullptr, exceptions, comments);
		}
		else LIMEN_JSON_PARSE_ENCODING(bson)
		else LIMEN_JSON_PARSE_ENCODING(cbor)
		else LIMEN_JSON_PARSE_ENCODING(msgpack)
		else LIMEN_JSON_PARSE_ENCODING(ubjson)
		else LIMEN_JSON_PARSE_ENCODING(bjdata)
#if LIMEN_USE_TOML
		else if ( settings.encoding == "toml" ) {
			T parsed = ext::toml::toJson( input );
			json = nlohmann::json::parse(parsed, nullptr, exceptions, comments);
		}
#endif
		else {
			// should probably default to json, not my problem
			LIMEN_MSG_ERROR("invalid encoding requested: {}", settings.encoding);
		}
#if LIMEN_EXCEPTIONS
	} catch ( nlohmann::json::parse_error& e ) {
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