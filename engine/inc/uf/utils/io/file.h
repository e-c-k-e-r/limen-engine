#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <fstream>

namespace pod {
	struct Range {
		size_t start;
		size_t len;
	};
	struct ScatterRequest {
		size_t start;
		size_t len;
		uint8_t* dest;
	};
}

namespace uf {
	namespace io {
		extern UF_API const uf::stl::string root;

		uf::stl::string UF_API absolute( const uf::stl::string& );
		uf::stl::string UF_API filename( const uf::stl::string& );
		uf::stl::string UF_API basename( const uf::stl::string& );
		uf::stl::string UF_API extension( const uf::stl::string& );
		uf::stl::string UF_API extension( const uf::stl::string&, int32_t );
		uf::stl::string UF_API remove_extension( const uf::stl::string& str );
		// a file's name without the compression it is stored with (graph.msgpack.lz4: graph.msgpack; .gz, .lz4)
		uf::stl::string UF_API uncompressed( const uf::stl::string& filename );
		uf::stl::string UF_API replace_extension( const uf::stl::string& str, const uf::stl::string& new_ext );
		uf::stl::string UF_API directory( const uf::stl::string& );
		uf::stl::string UF_API normalize( const uf::stl::string& );
		size_t UF_API size( const uf::stl::string& );
		uf::stl::vector<uf::stl::string> list( const uf::stl::string&, const uf::stl::string& = "" );
		
		bool UF_API readAsString( uf::stl::string&, const uf::stl::string&, const uf::stl::string& = "" );
		
		bool UF_API readAsBuffer( uf::stl::vector<uint8_t>&, const uf::stl::string&, const uf::stl::string& = "" );
		bool UF_API readAsBuffer( uf::stl::vector<uint8_t>&, const uf::stl::string&, size_t start, size_t len, const uf::stl::string& = "" );
		bool UF_API readAsBuffer( uf::stl::vector<uint8_t>&, const uf::stl::string&, const uf::stl::vector<pod::Range>& ranges, const uf::stl::string& = "" );

		// yuck!
		// wrapper in case this gets called without feeding into a buffer directly to avoid additional memory allocations
		inline uf::stl::string readAsString( const uf::stl::string& filename, const uf::stl::string& hash = "" ) {
			uf::stl::string string;
			readAsString( string, filename, hash );
			return string;
		}
		inline uf::stl::vector<uint8_t> readAsBuffer( const uf::stl::string& _filename, const uf::stl::string& hash = "" ) {
			uf::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, hash );
			return buffer;
		}
		inline uf::stl::vector<uint8_t> readAsBuffer( const uf::stl::string& _filename, size_t start, size_t len, const uf::stl::string& hash = "" ) {
			uf::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, start, len, hash );
			return buffer;
		}
		inline uf::stl::vector<uint8_t> readAsBuffer( const uf::stl::string& _filename, const uf::stl::vector<pod::Range>& ranges, const uf::stl::string& hash = "" ) {
			uf::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, ranges, hash );
			return buffer;
		}

		bool UF_API readScatter( const uf::stl::string& filename, uf::stl::vector<pod::ScatterRequest>& requests );

		size_t UF_API write( const uf::stl::string& filename, const void*, size_t = SIZE_MAX );
		template<typename T> inline size_t write( const uf::stl::string& filename, const uf::stl::vector<T>& buffer, size_t size = SIZE_MAX ) {
			return write( filename, buffer.data(), std::min( buffer.size(), size ) );
		}
		inline size_t write( const uf::stl::string& filename, const uf::stl::string& string, size_t size = SIZE_MAX ) {
			return write( filename, string.c_str(), std::min( string.size(), size ) );
		}
		
		bool UF_API decompress( uf::stl::vector<uint8_t>&, const uf::stl::string& );
		bool UF_API decompress( uf::stl::vector<uint8_t>&, const uf::stl::string&, size_t, size_t );
		bool UF_API decompress( uf::stl::vector<uint8_t>&, const uf::stl::string&, const uf::stl::vector<pod::Range>& );

		inline uf::stl::vector<uint8_t> decompress( const uf::stl::string& filename ) {
			uf::stl::vector<uint8_t> buffer;
			decompress( buffer, filename );
			return buffer;
		}
		inline uf::stl::vector<uint8_t> decompress( const uf::stl::string& filename, size_t start, size_t len ) {
			uf::stl::vector<uint8_t> buffer;
			decompress( buffer, filename, start, len );
			return buffer;
		}
		inline uf::stl::vector<uint8_t> decompress( const uf::stl::string& filename, const uf::stl::vector<pod::Range>& ranges ) {
			uf::stl::vector<uint8_t> buffer;
			decompress( buffer, filename, ranges );
			return buffer;
		}

		size_t UF_API compress( const uf::stl::string&, const void*, size_t = SIZE_MAX );
		template<typename T> inline size_t compress( const uf::stl::string& filename, const uf::stl::vector<T>& buffer, size_t size = SIZE_MAX ) {
			return compress( filename, buffer.data(), std::min( buffer.size(), size ) );
		}
		inline size_t compress( const uf::stl::string& filename, const uf::stl::string& string, size_t size = SIZE_MAX ) {
			return compress( filename, string.c_str(), std::min( string.size(), size ) );
		}

		uf::stl::string UF_API hash( const uf::stl::string& );
		bool UF_API exists( const uf::stl::string& );
		size_t UF_API mtime( const uf::stl::string& );
		bool UF_API mkdir( const uf::stl::string& );
		uf::stl::string UF_API assetType( const uf::stl::string& _filename );
		uf::stl::string UF_API assetScheme( const uf::stl::string& _filename );
		uf::stl::string UF_API resolveURI( const uf::stl::string&, const uf::stl::string& = "" ); // where a file is, as what the renderer and this platform read best (preferred)
		uf::stl::string UF_API locate( const uf::stl::string&, const uf::stl::string& = "" ); // where a file is, the one named: what is kept to be resolved later (by another renderer, after a swap)
		uf::stl::string UF_API preferred( const uf::stl::string& filename ); // what of a file the renderer and this platform read best (another of its name: a .dtex for one that draws the Dreamcast's images)
		uf::stl::string UF_API preferred( const uf::stl::string& filename, bool dtex ); // (a .dtex preferred or not, whatever draws)

		// splits "prefix://path/to/file" into "prefix://" and "path/to/file"
		inline void splitUri( const uf::stl::string& uri, uf::stl::string& prefix, uf::stl::string& relativePath ) {
			size_t pos = uri.find("://");
			if ( pos != uf::stl::string::npos ) {
				prefix = uri.substr(0, pos + 3);
				relativePath = uri.substr(pos + 3);
			} else {
				prefix = "";
				relativePath = uri;
			}
		}
	}
}