#if LIMEN_USE_TOML

#define TOML_HEADER_ONLY 0
#define TOML_ENABLE_FORMATTERS 1
#define TOML_IMPLEMENTATION

#if LIMEN_EXCEPTIONS
	#define TOML_EXCEPTIONS 1
#elif LIMEN_NO_EXCEPTIONS
	#define TOML_EXCEPTIONS 0
#else
	#define TOML_EXCEPTIONS 0
#endif
#include <toml++/toml.h>
#include <limen/ext/toml/toml.h>


#include <limen/ext/json/json.h>
#include <limen/utils/serialize/serializer.h>
using namespace std::string_view_literals;

TOML_NAMESPACE_START
{
	template<typename T>
	static void from_json(const ext::json::Value& j, value<T>& val) {
		assert(j.is<T>());
		*val = j.as<T>();
	}
	static void from_json(const ext::json::Value&, array&);

	template <typename T, typename Key>
	static void insert_from_json(table & tbl, Key && key, const ext::json::Value& val) {
		T v;
		from_json(val, v);

		tbl.insert_or_assign(static_cast<Key&&>(key), std::move(v));
	}

	template <typename T>
	static void insert_from_json(array & arr, const ext::json::Value& val) {
		T v;
		from_json(val, v);
		arr.push_back(std::move(v));
	}

	static void from_json(const ext::json::Value& j, table& tbl) {
		if ( j.is_null() ) return;
		
		if( !j.is_object() ) {
			LIMEN_MSG_ERROR("ERROR: {}", j.dump());
			return;
		}

		ext::json::forEach(j, [&]( const limen::stl::string& k, const ext::json::Value& v ){
			if ( v.is<std::string>() ) insert_from_json<toml::value<std::string>>(tbl, k, v);
			else if ( v.is<double>(true) ) insert_from_json<toml::value<double>>(tbl, k, v);
			else if ( v.is<int64_t>() ) insert_from_json<toml::value<int64_t>>(tbl, k, v);
			else if ( v.is<bool>() ) insert_from_json<toml::value<bool>>(tbl, k, v);
			else if (v.is_array()) insert_from_json<toml::array>(tbl, k, v);
			else insert_from_json<toml::table>(tbl, k, v);
		});
	}

	static void from_json(const ext::json::Value& j, array& arr) {
		ext::json::forEach(j, [&]( const ext::json::Value& v ){
			if ( v.is<std::string>() )
				insert_from_json<toml::value<std::string>>(arr, v);
			else if ( v.is<double>(true) ) insert_from_json<toml::value<double>>(arr, v);
			else if ( v.is<int64_t>() ) insert_from_json<toml::value<int64_t>>(arr, v);
			else if ( v.is<bool>() ) insert_from_json<toml::value<bool>>(arr, v);
			else if (v.is_array()) insert_from_json<toml::array>(arr, v);
			else insert_from_json<toml::table>(arr, v);
		});
	}
}
TOML_NAMESPACE_END;

limen::stl::string ext::toml::fromJson( const limen::stl::string& source ) {
	ext::json::Value j;
	ext::json::decode( j, source );

#if LIMEN_EXCEPTIONS
	try {
#endif
		::toml::table tbl;
		::toml::from_json( j, tbl );

		std::stringstream ss; ss << tbl;
		return ss.str();
#if LIMEN_EXCEPTIONS
	} catch ( const ::toml::parse_error& e ) {
		LIMEN_MSG_ERROR("TOML error: {}", e.what());
	}
	return "";
#endif
}
limen::stl::vector<uint8_t> ext::toml::fromJson( const limen::stl::vector<uint8_t>& source ) {
	ext::json::Value j;
	ext::json::decode( j, source );

#if LIMEN_EXCEPTIONS
	try {
#endif
		::toml::table tbl;
		::toml::from_json( j, tbl );

		std::stringstream ss; ss << tbl;
		limen::stl::string str = ss.str();
		return limen::stl::vector<uint8_t>{ str.begin(), str.end() };
#if LIMEN_EXCEPTIONS
	} catch ( const ::toml::parse_error& e ) {
		LIMEN_MSG_ERROR("TOML error: {}", e.what());
	}
	return {};
#endif
}
limen::stl::string ext::toml::toJson( const limen::stl::string& source ) {
#if LIMEN_EXCEPTIONS
	try {
#endif
	::toml::parse_result result = ::toml::parse( source );
	if ( !result ) {
		std::stringstream error; error << result.error();
		LIMEN_MSG_ERROR("TOML error: {}", error.str());
		return "";
	}
	std::stringstream ss; ss << ::toml::json_formatter{ result };
	return ss.str();
#if LIMEN_EXCEPTIONS
	} catch ( const ::toml::parse_error& e ) {
		LIMEN_MSG_ERROR("TOML error: {}", e.what());
	}
	return "";
#endif
}
limen::stl::vector<uint8_t> ext::toml::toJson( const limen::stl::vector<uint8_t>& source ) {
#if LIMEN_EXCEPTIONS
	try {
#endif
	std::string_view source_view( (const char*) source.data(), source.size() );
	::toml::parse_result result = ::toml::parse( source_view );
	if ( !result ) {
		std::stringstream error; error << result.error();
		LIMEN_MSG_ERROR("TOML error: {}", error.str());
		return {};
	}
	std::stringstream ss; ss << ::toml::json_formatter{ result };
	limen::stl::string str = ss.str();
	return limen::stl::vector<uint8_t>{ str.begin(), str.end() };
#if LIMEN_EXCEPTIONS
	} catch ( const ::toml::parse_error& e ) {
		LIMEN_MSG_ERROR("TOML error: {}", e.what());
	}
	return {};
#endif
}
#endif