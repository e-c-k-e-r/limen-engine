#pragma once

#include <uf/config.h>

#include <uf/utils/userdata/userdata.h>
#include <uf/ext/json/json.h>

#include <uf/utils/memory/string.h>
#include <type_traits>

namespace uf {
	class UF_API Serializer : public ext::json::Value {
	public:
		typedef uf::stl::string output_t;
		typedef uf::stl::string  input_t;
	
		Serializer() = default;
		Serializer( const uf::stl::string& str );
		Serializer( const ext::json::base_value& );
		Serializer( const ext::json::Value& );
		
		Serializer::output_t serialize( const ext::json::EncodingSettings& = {} ) const;
		
		template<typename T>
		void deserialize( const T& input, const ext::json::DecodingSettings& settings = {} ) {
			ext::json::decode( *this, input, settings );
		}

		static uf::stl::string resolveFilename( const uf::stl::string& filename, bool compareTimes = true );
		static uf::stl::string resolveFilename( const uf::stl::string& filename, const ext::json::EncodingSettings&, bool compareTimes = true );
		bool readFromFile( const uf::stl::string& from, const uf::stl::string& hash = "" );
		bool writeToFile( const uf::stl::string& to, const ext::json::EncodingSettings& = {} ) const;
		
		void merge( const uf::Serializer& other, bool priority = true );
		void import( const uf::Serializer& other );
		ext::json::Value& path( const uf::stl::string& );

		operator Serializer::output_t() const;
		uf::Serializer& operator=( const uf::stl::string& str );
		uf::Serializer& operator=( const ext::json::base_value& json );
		uf::Serializer& operator=( const ext::json::Value& json );
		uf::Serializer& operator<<( const uf::stl::string& str );
		uf::Serializer& operator>>( uf::stl::string& str );
		const uf::Serializer& operator>>( uf::stl::string& str ) const;
	};

	typedef Serializer Metadata;
}