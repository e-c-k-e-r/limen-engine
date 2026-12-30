#pragma once

#include <limen/config.h>
#include <limen/utils/image/image.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>

namespace ext {
	namespace valve {
		// a vmt: its shader under `shader`, its parameters by lowercase name with its includes and the blocks of the PC's dx level flattened in
		// values lowercase, a path's separators /
		struct Vmt {
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> values;
			bool has( const limen::stl::string& key ) const { return values.count( key ) > 0; }
			// the value when it is text, not a number; else the fallback
			limen::stl::string text( const limen::stl::string& key, const limen::stl::string& fallback = "" ) const;
			// the value when it is a number; else the fallback
			float number( const limen::stl::string& key, float fallback = 0 ) const;
		};
		bool loadVmt( Vmt& vmt, const limen::stl::string& filename );
		bool parseVmt( Vmt& vmt, const limen::stl::string& text );
		bool loadVtf( pod::Image& image, const limen::stl::string& filename );
		// a VTF's sheet (its resource 0x10: a particle material's frames, psheet.cpp): its sequences, each its frames, each the part of the picture it
		// is (left, top, right, bottom, 0 to 1) and for how long; false: none
		struct Sheet {
			struct Frame { pod::Vector4f uv = { 0, 0, 1, 1 }; float seconds = 0.0f; };
			struct Sequence { int32_t number = 0; bool clamp = false; limen::stl::vector<Frame> frames; };
			limen::stl::vector<Sequence> sequences;
		};
		bool vtfSheet( const limen::stl::string& filename, Sheet& sheet );
	}
}