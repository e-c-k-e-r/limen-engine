#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <sstream>

#include "io.h"

namespace uf {
	namespace string {
	//	bool match( const uf::stl::string& str, const uf::stl::string& r );
		bool UF_API isRegex( const uf::stl::string& str );
		uf::stl::vector<uf::stl::string> UF_API match( const uf::stl::string& str, const uf::stl::string& r );
		inline uf::stl::vector<uf::stl::string> matches( const uf::stl::string& str, const uf::stl::string& r ) { return uf::string::match( str, r ); }

		bool UF_API matched( const uf::stl::string& str, const uf::stl::string& r );
		// a wildcard pattern, all of the text: `*` any run of characters, `?` one
		bool UF_API globbed( const uf::stl::string& str, const uf::stl::string& pattern );

		uf::stl::string UF_API replace( const uf::stl::string&, const uf::stl::string&, const uf::stl::string& );
		uf::stl::string UF_API replace( const uf::stl::string&, const uf::stl::string&, const uf::stl::string&, bool regexp );
		uf::stl::string UF_API lowercase( const uf::stl::string& );
		uf::stl::string UF_API uppercase( const uf::stl::string& );
		uf::stl::string UF_API ltrim( const uf::stl::string& );
		uf::stl::string UF_API rtrim( const uf::stl::string& );
		uf::stl::string UF_API trim( const uf::stl::string& );
		uf::stl::vector<uf::stl::string> UF_API split( const uf::stl::string&, const uf::stl::string& );
		uf::stl::vector<uf::stl::string> UF_API split( const uf::stl::string&, char );
		uf::stl::string UF_API si( double value, const uf::stl::string& unit, size_t precision = 3 );
		bool UF_API contains( const uf::stl::string&, const uf::stl::string& );
		uf::stl::vector<const char*> UF_API cStrings( const uf::stl::vector<uf::stl::string>& );

		uf::stl::string UF_API namespaceGetLast( const uf::stl::string& name );
		uf::stl::string UF_API namespaceRemoveFirst( const uf::stl::string& name );
		uf::stl::string UF_API namespaceRemoveLast( const uf::stl::string& name );

		template<typename T>
		uf::stl::string /*UF_API*/ join( const T&, const uf::stl::string& = "\n", bool = false );
		template<typename T>
		uf::stl::string /*UF_API*/ toString( const T& );
	}
}

#include "ext.inl"