#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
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

namespace limen {
	namespace io {
		extern LIMEN_API const limen::stl::string root;

		limen::stl::string LIMEN_API absolute( const limen::stl::string& );
		limen::stl::string LIMEN_API filename( const limen::stl::string& );
		limen::stl::string LIMEN_API basename( const limen::stl::string& );
		limen::stl::string LIMEN_API extension( const limen::stl::string& );
		limen::stl::string LIMEN_API extension( const limen::stl::string&, int32_t );
		limen::stl::string LIMEN_API remove_extension( const limen::stl::string& str );
		// a file's name without the compression it is stored with (graph.msgpack.lz4: graph.msgpack; .gz, .lz4)
		limen::stl::string LIMEN_API uncompressed( const limen::stl::string& filename );
		limen::stl::string LIMEN_API replace_extension( const limen::stl::string& str, const limen::stl::string& new_ext );
		limen::stl::string LIMEN_API directory( const limen::stl::string& );
		limen::stl::string LIMEN_API normalize( const limen::stl::string& );
		size_t LIMEN_API size( const limen::stl::string& );
		limen::stl::vector<limen::stl::string> list( const limen::stl::string&, const limen::stl::string& = "" );
		
		bool LIMEN_API readAsString( limen::stl::string&, const limen::stl::string&, const limen::stl::string& = "" );
		
		bool LIMEN_API readAsBuffer( limen::stl::vector<uint8_t>&, const limen::stl::string&, const limen::stl::string& = "" );
		bool LIMEN_API readAsBuffer( limen::stl::vector<uint8_t>&, const limen::stl::string&, size_t start, size_t len, const limen::stl::string& = "" );
		bool LIMEN_API readAsBuffer( limen::stl::vector<uint8_t>&, const limen::stl::string&, const limen::stl::vector<pod::Range>& ranges, const limen::stl::string& = "" );

		// yuck!
		// wrapper in case this gets called without feeding into a buffer directly to avoid additional memory allocations
		inline limen::stl::string readAsString( const limen::stl::string& filename, const limen::stl::string& hash = "" ) {
			limen::stl::string string;
			readAsString( string, filename, hash );
			return string;
		}
		inline limen::stl::vector<uint8_t> readAsBuffer( const limen::stl::string& _filename, const limen::stl::string& hash = "" ) {
			limen::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, hash );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> readAsBuffer( const limen::stl::string& _filename, size_t start, size_t len, const limen::stl::string& hash = "" ) {
			limen::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, start, len, hash );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> readAsBuffer( const limen::stl::string& _filename, const limen::stl::vector<pod::Range>& ranges, const limen::stl::string& hash = "" ) {
			limen::stl::vector<uint8_t> buffer;
			readAsBuffer( buffer, _filename, ranges, hash );
			return buffer;
		}

		bool LIMEN_API readScatter( const limen::stl::string& filename, limen::stl::vector<pod::ScatterRequest>& requests );

		size_t LIMEN_API write( const limen::stl::string& filename, const void*, size_t = SIZE_MAX );
		template<typename T> inline size_t write( const limen::stl::string& filename, const limen::stl::vector<T>& buffer, size_t size = SIZE_MAX ) {
			return write( filename, buffer.data(), std::min( buffer.size(), size ) );
		}
		inline size_t write( const limen::stl::string& filename, const limen::stl::string& string, size_t size = SIZE_MAX ) {
			return write( filename, string.c_str(), std::min( string.size(), size ) );
		}
		
		bool LIMEN_API decompress( limen::stl::vector<uint8_t>&, const limen::stl::string& );
		bool LIMEN_API decompress( limen::stl::vector<uint8_t>&, const limen::stl::string&, size_t, size_t );
		bool LIMEN_API decompress( limen::stl::vector<uint8_t>&, const limen::stl::string&, const limen::stl::vector<pod::Range>& );

		inline limen::stl::vector<uint8_t> decompress( const limen::stl::string& filename ) {
			limen::stl::vector<uint8_t> buffer;
			decompress( buffer, filename );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> decompress( const limen::stl::string& filename, size_t start, size_t len ) {
			limen::stl::vector<uint8_t> buffer;
			decompress( buffer, filename, start, len );
			return buffer;
		}
		inline limen::stl::vector<uint8_t> decompress( const limen::stl::string& filename, const limen::stl::vector<pod::Range>& ranges ) {
			limen::stl::vector<uint8_t> buffer;
			decompress( buffer, filename, ranges );
			return buffer;
		}

		size_t LIMEN_API compress( const limen::stl::string&, const void*, size_t = SIZE_MAX );
		template<typename T> inline size_t compress( const limen::stl::string& filename, const limen::stl::vector<T>& buffer, size_t size = SIZE_MAX ) {
			return compress( filename, buffer.data(), std::min( buffer.size(), size ) );
		}
		inline size_t compress( const limen::stl::string& filename, const limen::stl::string& string, size_t size = SIZE_MAX ) {
			return compress( filename, string.c_str(), std::min( string.size(), size ) );
		}

		limen::stl::string LIMEN_API hash( const limen::stl::string& );
		bool LIMEN_API exists( const limen::stl::string& );
		size_t LIMEN_API mtime( const limen::stl::string& );
		bool LIMEN_API mkdir( const limen::stl::string& );
		limen::stl::string LIMEN_API assetType( const limen::stl::string& _filename );
		limen::stl::string LIMEN_API assetScheme( const limen::stl::string& _filename );
		limen::stl::string LIMEN_API resolveURI( const limen::stl::string&, const limen::stl::string& = "" ); // where a file is, as what the renderer and this platform read best (preferred)
		limen::stl::string LIMEN_API locate( const limen::stl::string&, const limen::stl::string& = "" ); // where a file is, the one named: what is kept to be resolved later (by another renderer, after a swap)
		limen::stl::string LIMEN_API preferred( const limen::stl::string& filename ); // what of a file the renderer and this platform read best (another of its name: a .dtex for one that draws the Dreamcast's images)
		limen::stl::string LIMEN_API preferred( const limen::stl::string& filename, bool dtex ); // (a .dtex preferred or not, whatever draws)
		// where Steam keeps its games: its steamapps/common folders, the base install's and each of libraryfolders.vdf's (none on the Dreamcast)
		limen::stl::vector<limen::stl::string> LIMEN_API steamLibraries();
		// a path under them (`Half-Life 2/hl2/hl2_pak_dir.vpk`, `SS2/`): the first library's that has it; "" none
		limen::stl::string LIMEN_API inSteamLibraries( const limen::stl::string& path );

		// splits "prefix://path/to/file" into "prefix://" and "path/to/file"
		inline void splitUri( const limen::stl::string& uri, limen::stl::string& prefix, limen::stl::string& relativePath ) {
			size_t pos = uri.find("://");
			if ( pos != limen::stl::string::npos ) {
				prefix = uri.substr(0, pos + 3);
				relativePath = uri.substr(pos + 3);
			} else {
				prefix = "";
				relativePath = uri;
			}
		}
	}
}