#pragma once

#include <limen/config.h>
#if LIMEN_USE_ZLIB

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>

namespace pod {
	struct ZipEntry {
		size_t offset;
		size_t compressedSize;
		size_t uncompressedSize;
		uint16_t compressionMethod;
	};
}

namespace ext {
	namespace zlib {
		extern LIMEN_API size_t bufferSize;
		
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string&, int = 15 + 32 );
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string& filename, size_t start, size_t len, int = 15 + 32 );
		bool LIMEN_API decompressFromFile( limen::stl::vector<uint8_t>&, const limen::stl::string& filename, const limen::stl::vector<pod::Range>& ranges, int = 15 + 32 );
		bool LIMEN_API decompressFromMemory( limen::stl::vector<uint8_t>&, const void*, size_t, size_t, int = 15 + 32 );
		bool LIMEN_API decompressScatter( const limen::stl::string& filename, limen::stl::vector<pod::ScatterRequest>& requests, int = 15 + 32 );
		
		size_t LIMEN_API compressToFile( const limen::stl::string&, const void*, size_t );
		bool LIMEN_API compress( limen::stl::vector<uint8_t>& out, const void* data, size_t size, int level = 6 ); // a zlib stream of it (what a PNG's data is), `level` 1 (fastest) to 9 (smallest); not on the Dreamcast, as compressToFile
		bool LIMEN_API directory( const limen::stl::vector<uint8_t>& buffer, limen::stl::unordered_map<limen::stl::string, pod::ZipEntry>& entries );
		
		pod::Mount LIMEN_API createZipMount( const limen::stl::string& uri, limen::stl::vector<uint8_t>& buffer, int priority = 0 );
		pod::Mount LIMEN_API createZipMount( const limen::stl::string& uri, limen::stl::vector<uint8_t>&& buffer, int priority = 0 );
		pod::Mount LIMEN_API createZipMount( const limen::stl::string& uri, const limen::stl::string& filename, int priority = 0 );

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