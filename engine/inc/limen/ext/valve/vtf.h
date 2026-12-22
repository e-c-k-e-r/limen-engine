#pragma once

#include <limen/config.h>
#include <limen/utils/image/image.h>
#include <limen/utils/memory/unordered_map.h>

namespace ext {
	namespace valve {
		// a vmt: its shader under `shader`, its parameters by lowercase name with its includes and the blocks of the PC's dx level flattened in
		// values lowercase, a path's separators /
		struct LIMEN_API Vmt {
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> values;
			bool has( const limen::stl::string& key ) const { return values.count( key ) > 0; }
			// the value when it is text, not a number; else the fallback
			limen::stl::string text( const limen::stl::string& key, const limen::stl::string& fallback = "" ) const;
			// the value when it is a number; else the fallback
			float number( const limen::stl::string& key, float fallback = 0 ) const;
		};
		bool LIMEN_API loadVmt( Vmt& vmt, const limen::stl::string& filename );
		bool LIMEN_API parseVmt( Vmt& vmt, const limen::stl::string& text );
		bool LIMEN_API loadVtf( pod::Image& image, const limen::stl::string& filename );
	}
}