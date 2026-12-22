#pragma once

#include <limen/config.h>
#if LIMEN_USE_LZ4

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>

namespace ext {
	namespace lz4 {
		extern LIMEN_API size_t bufferSize;
		
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string& );
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string& filename, size_t start, size_t len );
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string& filename, const limen::stl::vector<pod::Range>& ranges );
		bool LIMEN_API decompressFromMemory( limen::stl::vector<uint8_t>&, const void*, size_t, size_t );
		bool LIMEN_API decompressScatter( const limen::stl::string& filename, limen::stl::vector<pod::ScatterRequest>& requests );
		
		size_t LIMEN_API compressToFile( const limen::stl::string&, const void*, size_t );
		bool LIMEN_API compressToMemory( limen::stl::vector<uint8_t>&, const void*, size_t ); // a frame, as decompressFromMemory reads it
		pod::Mount LIMEN_API createZipMount( const limen::stl::string& uri, limen::stl::vector<uint8_t>& buffer, int priority = 0 );

		inline limen::stl::vector<uint8_t> decompressFromFile( const limen::stl::string& filename ) {
			limen::stl::vector<uint8_t> buffer;
			decompressFromFile( buffer, filename );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> decompressFromFile( const limen::stl::string& filename, size_t start, size_t len ) {
			limen::stl::vector<uint8_t> buffer;
			decompressFromFile( buffer, filename, start, len );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> decompressFromFile( const limen::stl::string& filename, const limen::stl::vector<pod::Range>& ranges ) {
			limen::stl::vector<uint8_t> buffer;
			decompressFromFile( buffer, filename, ranges );
			return buffer;
		}
	}
}

#endif