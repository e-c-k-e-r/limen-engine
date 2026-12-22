#pragma once

#include <limen/config.h>

#if LIMEN_USE_DEPRECATED_STRING
#include "encoding.h"

#include <limen/utils/memory/string.h>
#include <cstring>
#include <locale>

namespace limen {
	class LIMEN_API String {
	public:
		typedef limen::locale::Utf8 						encoding_t;
		typedef limen::String::encoding_t::literal_t		literal_t;
	#if __clang__
		typedef std::basic_string<char> 				string_t;
	#else
		typedef std::basic_string<literal_t> 			string_t;
	#endif

		typedef limen::String::string_t::iterator 			iterator_t;
		typedef limen::String::string_t::const_iterator 	const_iterator_t;
	protected:
		limen::String::string_t m_string;
	public:
	/// C-tors
	// 	Default C-tor
		LIMEN_API_CALL String();
	// 	ANSI literals/strings
		LIMEN_API_CALL String( char ch );
		LIMEN_API_CALL String( const char* c_str );
		LIMEN_API_CALL String( const std::basic_string<char>& str );

	// 	Wide literals/strings
		LIMEN_API_CALL String( wchar_t ch );
		LIMEN_API_CALL String( const wchar_t* c_str );
		LIMEN_API_CALL String( const std::basic_string<wchar_t>& str );

	// 	UTF-8 literals/strings
		LIMEN_API_CALL String( uint8_t ch );
		LIMEN_API_CALL String( const uint8_t* c_str );
		LIMEN_API_CALL String( const std::basic_string<uint8_t>& str );
	// 	UTF-16 literals/strings
		LIMEN_API_CALL String( uint16_t ch );
		LIMEN_API_CALL String( const uint16_t* c_str );
		LIMEN_API_CALL String( const std::basic_string<uint16_t>& str );
	// 	UTF-32 literals/strings
		LIMEN_API_CALL String( uint32_t ch );
		LIMEN_API_CALL String( const uint32_t* c_str );
		LIMEN_API_CALL String( const std::basic_string<uint32_t>& str );
	//	~String();

	// 	Parses bytes
		void LIMEN_API_CALL parse( char ch );
		void LIMEN_API_CALL parse( const char* c_str );
		void LIMEN_API_CALL parse( const std::basic_string<char>& str );

	// 	Wide literals/strings
		void LIMEN_API_CALL parse( wchar_t ch );
		void LIMEN_API_CALL parse( const wchar_t* c_str );
		void LIMEN_API_CALL parse( const std::basic_string<wchar_t>& str );

	// 	UTF-8 literals/strings
		void LIMEN_API_CALL parse( uint8_t ch );
		void LIMEN_API_CALL parse( const uint8_t* c_str );
		void LIMEN_API_CALL parse( const std::basic_string<uint8_t>& str );
	// 	UTF-16 literals/strings
		void LIMEN_API_CALL parse( uint16_t ch );
		void LIMEN_API_CALL parse( const uint16_t* c_str );
		void LIMEN_API_CALL parse( const std::basic_string<uint16_t>& str );
	// 	UTF-32 literals/strings
		void LIMEN_API_CALL parse( uint32_t ch );
		void LIMEN_API_CALL parse( const uint32_t* c_str );
		void LIMEN_API_CALL parse( const std::basic_string<uint32_t>& str );

	// 	Converts using Encoding
		template<typename Encoding>
		std::basic_string<typename Encoding::literal_t> LIMEN_API_CALL translate() const {
			typedef std::basic_string<typename Encoding::literal_t> string_t;
			string_t res;
			for ( auto x : this->m_string ) {
				uint32_t codepoint = Encoding::decode( &x, &x + 1 );
				uint8_t chars[4] = { 0, 0, 0, 0 };
				String::encoding_t::encode( codepoint, &chars[0] );
				res += string_t((typename Encoding::literal_t*) chars);
			}
			return res;
		}
	// 	Access internal string
		limen::String::string_t& LIMEN_API_CALL getString();
		const limen::String::string_t& LIMEN_API_CALL getString() const;
	// 	Access internal string as a C string
		literal_t* LIMEN_API_CALL c_str();
		const literal_t* LIMEN_API_CALL c_str() const;
	// 	Append
		void LIMEN_API_CALL operator +=( char ch );
		void LIMEN_API_CALL operator +=( wchar_t ch );
		void LIMEN_API_CALL operator +=( uint8_t ch );
		void LIMEN_API_CALL operator +=( uint16_t ch );
		void LIMEN_API_CALL operator +=( uint32_t ch );
	// 	Truncate
		limen::String& LIMEN_API_CALL operator --();
		limen::String LIMEN_API_CALL operator --(int);
		limen::String& LIMEN_API_CALL operator -=( std::size_t i );
	// 	Convert to standard string
		LIMEN_API_CALL operator limen::stl::string();
		LIMEN_API_CALL operator limen::stl::string() const;
	// 	Convert to standard wide string
		LIMEN_API_CALL operator std::wstring();
		LIMEN_API_CALL operator std::wstring() const;
	// 	Write to an output stream
		friend std::ostream& operator <<( std::ostream& os, const limen::String& string ) {
			auto* pointer = string.getString().c_str();
			limen::stl::string str = (const char*) pointer;
			return os << str;
		}
	};
}
#endif