#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>

#if LIMEN_USE_TOML
namespace ext {
	namespace toml {
		
		limen::stl::string LIMEN_API toJson( const limen::stl::string& );
		limen::stl::vector<uint8_t> LIMEN_API toJson( const limen::stl::vector<uint8_t>& );
		
		limen::stl::string LIMEN_API fromJson( const limen::stl::string& );
		limen::stl::vector<uint8_t> LIMEN_API fromJson( const limen::stl::vector<uint8_t>& );
	}
}
#endif