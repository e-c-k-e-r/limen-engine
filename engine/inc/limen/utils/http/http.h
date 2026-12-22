#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace limen {
	struct LIMEN_API Http {
		limen::stl::string header;
		limen::stl::string response;
		size_t contentLength;
		size_t mtime;

		char* effective;
		long code;
		double elapsed;
	};
	namespace http {
		limen::Http LIMEN_API get( const limen::stl::string& );
		limen::Http LIMEN_API head( const limen::stl::string& );
		limen::Http LIMEN_API post( const limen::stl::string&, const void* data, size_t len );
	}
}