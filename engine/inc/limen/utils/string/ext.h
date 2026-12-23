#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/io/fmt.h>
#include <sstream>
#include <string_view>
#include <type_traits>
#include <ctime>

#include "io.h"

namespace limen {
	namespace string {
	//	bool match( const limen::stl::string& str, const limen::stl::string& r );
		bool LIMEN_API isRegex( const limen::stl::string& str );
		limen::stl::vector<limen::stl::string> LIMEN_API match( const limen::stl::string& str, const limen::stl::string& r );
		inline limen::stl::vector<limen::stl::string> matches( const limen::stl::string& str, const limen::stl::string& r ) { return limen::string::match( str, r ); }

		bool LIMEN_API matched( const limen::stl::string& str, const limen::stl::string& r );
		// a wildcard pattern, all of the text: `*` any run of characters, `?` one
		bool LIMEN_API globbed( const limen::stl::string& str, const limen::stl::string& pattern );

		limen::stl::string LIMEN_API replace( const limen::stl::string&, const limen::stl::string&, const limen::stl::string& );
		limen::stl::string LIMEN_API replace( const limen::stl::string&, const limen::stl::string&, const limen::stl::string&, bool regexp );
		limen::stl::string LIMEN_API lowercase( const limen::stl::string& );
		limen::stl::string LIMEN_API uppercase( const limen::stl::string& );
		limen::stl::string LIMEN_API ltrim( const limen::stl::string& );
		limen::stl::string LIMEN_API rtrim( const limen::stl::string& );
		limen::stl::string LIMEN_API trim( const limen::stl::string& );
		limen::stl::vector<limen::stl::string> LIMEN_API split( const limen::stl::string&, const limen::stl::string& );
		limen::stl::vector<limen::stl::string> LIMEN_API split( const limen::stl::string&, char );
		limen::stl::string LIMEN_API si( double value, const limen::stl::string& unit, size_t precision = 3 );
		// a local time as strftime writes it ("%Y-%m-%d"), without fmt's chrono (which wants a std::locale)
		limen::stl::string LIMEN_API time( const char* format, std::time_t at );
		bool LIMEN_API contains( const limen::stl::string&, const limen::stl::string& );
		limen::stl::vector<const char*> LIMEN_API cStrings( const limen::stl::vector<limen::stl::string>& );

		limen::stl::string LIMEN_API namespaceGetLast( const limen::stl::string& name );
		limen::stl::string LIMEN_API namespaceRemoveFirst( const limen::stl::string& name );
		limen::stl::string LIMEN_API namespaceRemoveLast( const limen::stl::string& name );

		template<typename T>
		limen::stl::string /*LIMEN_API*/ join( const T&, const limen::stl::string& = "\n", bool = false );
		template<typename T>
		limen::stl::string /*LIMEN_API*/ toString( const T& );

		// text built a piece at a time, as an ostringstream writes it (a float as %g, a bool as 1 or 0) without iostreams, whose locales
		// cost the Dreamcast a quarter of a megabyte
		class Builder {
		public:
			template<typename T> Builder& operator<<( const T& value ) {
				using V = std::decay_t<T>;
				if constexpr ( std::is_same_v<V, bool> ) m_text += value ? '1' : '0';
				else if constexpr ( std::is_same_v<V, char> ) m_text += value;
				else if constexpr ( std::is_convertible_v<const T&, std::string_view> ) m_text += std::string_view( value );
				else if constexpr ( std::is_floating_point_v<V> ) m_text += FMT_FORMAT( "{:g}", value );
				else if constexpr ( std::is_pointer_v<V> ) m_text += FMT_FORMAT( "{}", (const void*) value );
				else m_text += FMT_FORMAT( "{}", +value );
				return *this;
			}
			const limen::stl::string& str() const { return m_text; }
		private:
			limen::stl::string m_text;
		};
	}
}

#include "ext.inl"