#pragma once

#include <uf/config.h>
#include <uf/utils/image/image.h>
#include <uf/utils/memory/unordered_map.h>

namespace ext {
	namespace valve {
		// a vmt: its shader under `shader`, its parameters by lowercase name with its includes and the blocks of the PC's dx level flattened in
		// values lowercase, a path's separators /
		struct UF_API Vmt {
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> values;
			bool has( const uf::stl::string& key ) const { return values.count( key ) > 0; }
			// the value when it is text, not a number; else the fallback
			uf::stl::string text( const uf::stl::string& key, const uf::stl::string& fallback = "" ) const;
			// the value when it is a number; else the fallback
			float number( const uf::stl::string& key, float fallback = 0 ) const;
		};
		bool UF_API loadVmt( Vmt& vmt, const uf::stl::string& filename );
		bool UF_API parseVmt( Vmt& vmt, const uf::stl::string& text );
		bool UF_API loadVtf( pod::Image& image, const uf::stl::string& filename );
	}
}