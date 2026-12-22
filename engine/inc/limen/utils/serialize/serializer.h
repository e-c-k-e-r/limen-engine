#pragma once

#include <limen/config.h>

#include <limen/utils/userdata/userdata.h>
#include <limen/ext/json/json.h>

#include <limen/utils/memory/string.h>
#include <type_traits>

namespace limen {
	class LIMEN_API Serializer : public ext::json::Value {
	public:
		typedef limen::stl::string output_t;
		typedef limen::stl::string  input_t;
	
		Serializer() = default;
		Serializer( const limen::stl::string& str );
		Serializer( const ext::json::base_value& );
		Serializer( const ext::json::Value& );
		
		Serializer::output_t serialize( const ext::json::EncodingSettings& = {} ) const;
		
		template<typename T>
		void deserialize( const T& input, const ext::json::DecodingSettings& settings = {} ) {
			ext::json::decode( *this, input, settings );
		}

		static limen::stl::string resolveFilename( const limen::stl::string& filename, bool compareTimes = true );
		static limen::stl::string resolveFilename( const limen::stl::string& filename, const ext::json::EncodingSettings&, bool compareTimes = true );
		bool readFromFile( const limen::stl::string& from, const limen::stl::string& hash = "" );
		bool writeToFile( const limen::stl::string& to, const ext::json::EncodingSettings& = {} ) const;
		
		void merge( const limen::Serializer& other, bool priority = true );
		void import( const limen::Serializer& other );
		ext::json::Value& path( const limen::stl::string& );

		operator Serializer::output_t() const;
		limen::Serializer& operator=( const limen::stl::string& str );
		limen::Serializer& operator=( const ext::json::base_value& json );
		limen::Serializer& operator=( const ext::json::Value& json );
		limen::Serializer& operator<<( const limen::stl::string& str );
		limen::Serializer& operator>>( limen::stl::string& str );
		const limen::Serializer& operator>>( limen::stl::string& str ) const;
	};
}