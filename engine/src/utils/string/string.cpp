#if LIMEN_USE_DEPRECATED_STRING
limen::stl::string limen::locale::current;

#include <limen/utils/string/string.h>
#include <limen/utils/string/encoding.h>


limen::String::String() {
}
// 	ANSI literals/strings
limen::String::String( char ch ) {
//	this->m_string += ch;
	this->parse( ch );
}
limen::String::String( const char* c_str ) {
//	this->m_string = (const uint8_t*) c_str;
	this->parse( c_str );
}
limen::String::String( const std::basic_string<char>& str ) {
//	this->m_string = (const uint8_t*) str.c_str();
	this->parse( str );
}
// 	Wide literals/strings
limen::String::String( wchar_t ch ) {
	this->parse(ch);
}
limen::String::String( const wchar_t* c_str ) {
	this->parse(c_str);
}
limen::String::String( const std::basic_string<wchar_t>& str ) {
	this->parse(str);
}
// 	UTF-8 literals/strings
limen::String::String( uint8_t ch ) {
	this->parse(ch);
}
limen::String::String( const uint8_t* c_str ) {
	this->parse(c_str);
}
limen::String::String( const std::basic_string<uint8_t>& str ) {
	this->parse(str);
}
// 	UTF-16 literals/strings
limen::String::String( uint16_t ch ) {
	this->parse(ch);
}
limen::String::String( const uint16_t* c_str ) {
	this->parse(c_str);
}
limen::String::String( const std::basic_string<uint16_t>& str ) {
	this->parse(str);
}
// 	UTF-32 literals/strings
limen::String::String( uint32_t ch ) {
	this->parse(ch);
}
limen::String::String( const uint32_t* c_str ) {
	this->parse(c_str);
}
limen::String::String( const std::basic_string<uint32_t>& str ) {
	this->parse(str);
}

// 	Parses ANSI/ASCII
void limen::String::parse( char ch ) {
	this->m_string += ch;
/*
	uint32_t codepoint = limen::locale::Ansi::decode( ch, ch );
	uint8_t chars[4] = { 0, 0, 0, 0 };
	String::encoding_t::encode( codepoint, &chars[0] );
	this->m_string += limen::String::string_t(chars);
*/
}
void limen::String::parse( const char* c_str ) {
//	this->m_string = c_str;
	this->parse(std::basic_string<char>(c_str));
}
void limen::String::parse( const std::basic_string<char>& str ) {
//	this->m_string = str;
	for ( auto ch : str ) this->parse(ch);
}

// 	Wide literals/strings
void limen::String::parse( wchar_t ch ) {
	switch ( sizeof(wchar_t) * 8 ) {
		case 16: this->parse((uint16_t) ch); break;
		case 32: this->parse((uint32_t) ch); break;
	}
}
void limen::String::parse( const wchar_t* c_str ) {
	this->parse(std::basic_string<wchar_t>(c_str));
}
void limen::String::parse( const std::basic_string<wchar_t>& str ) {
	switch ( sizeof(wchar_t) * 8 ) {
		case 16:
			for ( auto ch : str ) this->parse((uint16_t)ch);
		break;
		case 32:
			for ( auto ch : str ) this->parse((uint32_t)ch);
		break;
	}
}

// 	UTF-8 literals/strings
void limen::String::parse( uint8_t ch ) {
//	this->m_string += ch;
	uint32_t codepoint = limen::locale::Utf8::decode( &ch, &ch + 1 );
	uint8_t chars[4] = { 0, 0, 0, 0 };
	String::encoding_t::encode( codepoint, &chars[0] );
	this->m_string += limen::String::string_t(chars);
}
void limen::String::parse( const uint8_t* c_str ) {
//	this->m_string = c_str;
	this->parse(std::basic_string<uint8_t>(c_str));
}
void limen::String::parse( const std::basic_string<uint8_t>& str ) {
//	this->m_string = str;
	for ( auto ch : str ) this->parse(ch);
}
// 	UTF-16 literals/strings
void limen::String::parse( uint16_t ch ) {
	uint32_t codepoint = limen::locale::Utf16::decode( &ch, &ch + 1 );
	uint8_t chars[4] = { 0, 0, 0, 0 };
	String::encoding_t::encode( codepoint, &chars[0] );
	this->m_string += limen::String::string_t(chars);
}
void limen::String::parse( const uint16_t* c_str ) {
	this->parse(std::basic_string<uint16_t>(c_str));
}
void limen::String::parse( const std::basic_string<uint16_t>& str ) {
	for ( auto ch : str ) this->parse(ch);
}
// 	UTF-32 literals/strings
void limen::String::parse( uint32_t ch ) {
	uint32_t codepoint = ch;
	uint8_t chars[4] = { 0, 0, 0, 0 };
	String::encoding_t::encode( codepoint, &chars[0] );
	this->m_string += limen::String::string_t(chars);
}
void limen::String::parse( const uint32_t* c_str ) {
	this->parse(std::basic_string<uint32_t>(c_str));
}
void limen::String::parse( const std::basic_string<uint32_t>& str ) {
	for ( auto ch : str ) this->parse(ch);
}

//
limen::String::string_t& limen::String::getString() {
	return this->m_string;
}
const limen::String::string_t& limen::String::getString() const {
	return this->m_string;
}
// 
limen::String::literal_t* limen::String::c_str() {
	return (limen::String::literal_t*) this->m_string.c_str();
}
const limen::String::literal_t* limen::String::c_str() const {
	return (const limen::String::literal_t*) this->m_string.c_str();
}
//
void limen::String::operator +=( char ch ) {
	this->parse(ch);
}
void limen::String::operator +=( wchar_t ch ) {
	this->parse(ch);
}
void limen::String::operator +=( uint8_t ch ) {
	this->parse(ch);
}
void limen::String::operator +=( uint16_t ch ) {
	this->parse(ch);
}
void limen::String::operator +=( uint32_t ch ) {
	this->parse(ch);
}
// Truncate
limen::String& limen::String::operator --() {
	this->m_string.pop_back();
	return *this;
}
limen::String limen::String::operator --(int) {
	auto before = this->m_string;
	this->m_string.pop_back();
	return before;
}
limen::String& limen::String::operator -=( std::size_t i ) {
	for ( std::size_t ii = 0; ii < i; ++ii ) this->m_string.pop_back();
	return *this;
}
// 
limen::String::operator limen::stl::string() {
	return limen::stl::string((char*) this->c_str());
}
limen::String::operator limen::stl::string() const {
	return limen::stl::string((const char*) this->c_str());
}
// 
limen::String::operator std::wstring() {
	switch ( sizeof(wchar_t) * 8 ) {
		case 16: {
			std::basic_string<uint16_t> w_str = this->translate<limen::locale::Utf16>();
			return std::wstring((wchar_t*) w_str.c_str());
		}
		case 32: {
			std::basic_string<uint32_t> w_str = this->translate<limen::locale::Utf32	>();
			return std::wstring((wchar_t*) w_str.c_str());
		}
	}
	std::wstring w_str;
	for ( auto c : this->m_string ) w_str += c;
	return w_str;
}
limen::String::operator std::wstring() const {
	switch ( sizeof(wchar_t) * 8 ) {
		case 16: {
			std::basic_string<uint16_t> w_str = this->translate<limen::locale::Utf16>();
			return std::wstring((wchar_t*) w_str.c_str());
		}
		case 32: {	
			std::basic_string<uint32_t> w_str = this->translate<limen::locale::Utf32>();
			return std::wstring((wchar_t*) w_str.c_str());
		}
	}
	std::wstring w_str;
	for ( auto c : this->m_string ) w_str += c;
	return w_str;
}
#endif