#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/string/hash.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/engine/ext.h>
#include <limen/utils/renderer/backend.h>

#include <sys/stat.h>
#include <algorithm>
#include <fstream>
#include <limen/ext/zlib/zlib.h>
#include <limen/ext/lz4/lz4.h>

#ifdef WINDOWS
	#include <direct.h>
	#define GetCurrentDir _getcwd
#else
	#include <unistd.h>
	#define GetCurrentDir getcwd
#endif

#define CACHE_QUERIES 1

// cache queries by key and value in the event of redundant I/O or string processing calls (namely for exists)
// needs to be gated to limen::ready because of thread_local shenanigans
#if CACHE_QUERIES
	#define QUERY_CACHE( query, type )\
		static thread_local std::pair<limen::stl::string, type> qkv;\
		const bool cache_ok = limen::ready;\
		if ( cache_ok && !qkv.first.empty() && qkv.first == query ) return qkv.second;\
		if ( cache_ok ) qkv.first = query;

	#define CACHE_QUERY( value ) ( cache_ok ? ( qkv.second = value ) : value );
#else
	#define QUERY_CACHE( query, type ) {}
	#define CACHE_QUERY( value ) value;
#endif

namespace {
	limen::stl::string resolveURI( const limen::stl::string& _filename, const limen::stl::string& _root = "" ) {
		QUERY_CACHE( _root + _filename, limen::stl::string );
		if ( _filename.length() >= 8 && _filename.substr(0,8) == "https://" ) return CACHE_QUERY(_filename);

		limen::stl::string f = limen::io::normalize( _filename );
		limen::stl::string root = limen::io::normalize( _root );
		bool schemeResolved = f.find("://") != limen::stl::string::npos;
		bool fAlreadyHasScheme = schemeResolved;

		// process macros (only %root%)
		if ( !schemeResolved && f.starts_with("%root%") ) {
			f = f.substr(6);
			root = "data://";
			schemeResolved = true;
		}

		// explicit relative path
		if ( !schemeResolved && f.length() >= 2 && f.substr(0, 2) == "./" ) {
			f = f.substr(2);
			if ( root.empty() ) schemeResolved = true;
		}

		// explicit absolute
		if ( !fAlreadyHasScheme && f.length() > 0 && f[0] == '/' ) {
			root = "";
		}

		// deduce scheme and apply
		if ( !schemeResolved && f.substr(0, 3) != "../" ) {
			if ( root.empty() ) {
				limen::stl::string deducedScheme = limen::io::assetScheme( f );

				if ( deducedScheme != "data://" ) {
					root = deducedScheme;
					schemeResolved = true;
				} else {
					root = deducedScheme;
				}
			}
		}

		// absolute system paths
		bool isWindowsAbsolute = !fAlreadyHasScheme && f.length() >= 2 && std::isalpha(f[0]) && f[1] == ':';
		bool isUnixAbsolute = !fAlreadyHasScheme && !schemeResolved && f.length() > 0 && f[0] == '/';

		if ( isWindowsAbsolute || isUnixAbsolute ) {
			root = "sys://";
			if ( isUnixAbsolute ) f = f.substr(1); // might not be necessary because of the final normalization?
		}

		// apply root
		if ( !fAlreadyHasScheme && !root.empty() ) {
			if ( f.length() > 0 && f[0] == '/' ) f = f.substr(1);

			// remove cringe like `tex://materials/`: the scheme's folder as data/ lays it out, else the folder of the first mount of it (whatever mounts over it)
			bool laidOut = false;
			for ( const auto& scheme : limen::vfs::schemes ) {
				if ( root != scheme.prefix || scheme.folder.empty() ) continue;
				if ( f.starts_with( scheme.folder + "/" ) ) f = f.substr( scheme.folder.length() + 1 );
				laidOut = true;
				break;
			}
			limen::vfs::Lock mounted;
			for ( const auto& mount : limen::vfs::mounts ) {
				if ( laidOut ) break;
				if ( root != mount.prefix ) continue;

				limen::stl::string target = mount.path;
				if (target.back() == '/') target.pop_back();
				target = target.substr(target.find_last_of('/') + 1) + "/";

				if ( f.starts_with(target) ) f = f.substr(target.length());
				break;
			}

			if ( root.back() != '/') root += "/";
			f = root + f;
		}

		return CACHE_QUERY(limen::io::normalize( f ));
	}
}

const limen::stl::string limen::io::root = LIMEN_IO_ROOT;

limen::stl::string limen::io::absolute( const limen::stl::string& path ) {
	QUERY_CACHE( path, limen::stl::string );
	char buff[FILENAME_MAX];
	GetCurrentDir( buff, FILENAME_MAX );
	return CACHE_QUERY(limen::stl::string(buff) + path);
}
limen::stl::string limen::io::filename( const limen::stl::string& str ) {
	QUERY_CACHE( str, limen::stl::string );
	return CACHE_QUERY(str.substr( str.find_last_of('/') + 1 ));
}
limen::stl::string limen::io::basename( const limen::stl::string& filename ) {
	QUERY_CACHE( filename, limen::stl::string );
	limen::stl::string str = limen::io::filename( filename );
	limen::stl::string extension = limen::io::extension( filename );
	return CACHE_QUERY(limen::string::replace( str, "." + extension, "" ));
}
limen::stl::string limen::io::uncompressed( const limen::stl::string& filename ) {
	for ( const char* suffix : { ".gz", ".lz4" } ) if ( filename.ends_with( suffix ) ) return filename.substr( 0, filename.size() - std::strlen( suffix ) );
	return filename;
}
limen::stl::string limen::io::extension( const limen::stl::string& str ) {
	QUERY_CACHE( str, limen::stl::string );
	limen::stl::string filename = limen::io::filename(str);
	return CACHE_QUERY(filename.substr( filename.find_last_of('.') + 1 ));
}
limen::stl::string limen::io::extension( const limen::stl::string& str, int32_t count ) {
	limen::stl::string filename = limen::io::filename(str);
	limen::stl::string extension = "";
	auto split = limen::string::split( filename, "." );
	size_t offset = split.size() - 1;
	if ( count < 0 ) {
		offset = -count;
	} else {
		offset = split.size() - count;
	}
	for ( size_t i = offset; i < split.size(); ++i ) {
		extension += split[i];
		if ( i + 1 < split.size() ) extension += ".";
	}
	return extension;
}
limen::stl::string limen::io::remove_extension( const limen::stl::string& str ) {
	QUERY_CACHE( str, limen::stl::string );
	size_t last_dot = str.find_last_of('.');
	size_t last_slash = str.find_last_of('/');
	if ( last_dot != limen::stl::string::npos && (last_slash == limen::stl::string::npos || last_dot > last_slash) ) {
		return CACHE_QUERY(str.substr( 0, last_dot ));
	}
	return CACHE_QUERY(str);
}
limen::stl::string limen::io::replace_extension( const limen::stl::string& str, const limen::stl::string& new_ext ) {
	QUERY_CACHE( str + new_ext, limen::stl::string );
	limen::stl::string base = limen::io::remove_extension( str );
	if ( new_ext.empty() ) return CACHE_QUERY(base);
	if ( new_ext[0] == '.' ) return CACHE_QUERY(base + new_ext);
	return CACHE_QUERY(base + "." + new_ext);
}
limen::stl::string limen::io::directory( const limen::stl::string& str ) {
	QUERY_CACHE( str, limen::stl::string );
	const size_t at = str.find_last_of('/');
	if ( at == limen::stl::string::npos ) return CACHE_QUERY(limen::stl::string());
	return CACHE_QUERY(str.substr( 0, at ) + "/");
}
limen::stl::vector<limen::stl::string> limen::io::list( const limen::stl::string& dir, const limen::stl::string& extension ) {
	QUERY_CACHE( dir + extension, limen::stl::vector<limen::stl::string> );
	return CACHE_QUERY(limen::vfs::list( limen::io::resolveURI(dir), extension ));
}
size_t limen::io::size( const limen::stl::string& filename ) {
	QUERY_CACHE( filename, size_t );
	return CACHE_QUERY(limen::vfs::size( limen::io::resolveURI(filename) ));
}
limen::stl::string limen::io::normalize( const limen::stl::string& path ) {
	QUERY_CACHE( path, limen::stl::string );
	limen::stl::string clean = path;

	std::replace(clean.begin(), clean.end(), '\\', '/');

	clean = limen::string::replace(clean, "/./", "/", false); // explicitly set as non-regex

	size_t schemePos = clean.find("://");
	limen::stl::string scheme = "";
	if ( schemePos != limen::stl::string::npos ) {
		scheme = clean.substr(0, schemePos + 3);
		clean = clean.substr(schemePos + 3);
	}

	clean = limen::string::replace(clean, "//", "/");

	// a/../b is b: a folder walked out of again is never asked for (a mount over another that has no `a`, an addon's folder, would refuse the
	// path); a leading .. stays
	if ( clean == ".." || clean.starts_with( "../" ) || clean.find( "/../" ) != limen::stl::string::npos || clean.ends_with( "/.." ) ) {
		const bool absolute = clean.front() == '/', trailing = clean.back() == '/';
		limen::stl::vector<limen::stl::string> parts;
		size_t from = 0;
		while ( from <= clean.size() ) {
			size_t to = clean.find( '/', from );
			if ( to == limen::stl::string::npos ) to = clean.size();
			const auto part = clean.substr( from, to - from );
			from = to + 1;
			if ( part.empty() || part == "." ) continue;
			if ( part == ".." && !parts.empty() && parts.back() != ".." ) parts.pop_back();
			else if ( part != ".." || !absolute ) parts.emplace_back( part );
		}
		clean = absolute ? "/" : "";
		for ( size_t i = 0; i < parts.size(); ++i ) clean += ( i ? "/" : "" ) + parts[i];
		if ( trailing && !parts.empty() ) clean += "/";
	}

	return CACHE_QUERY(scheme + clean);
}
// would just use readAsBuffer and convert to string, but that's double the memory cost
bool limen::io::readAsString( limen::stl::string& buffer, const limen::stl::string& _filename, const limen::stl::string& hash ) {
	buffer.clear();
	limen::stl::string filename = limen::io::normalize( _filename );
	limen::stl::string extension = limen::io::extension( filename );

	if ( extension == "gz" || extension == "lz4" ) {
		auto decompressed = limen::io::decompress( filename );
		buffer.resize(decompressed.size());
		buffer.assign(decompressed.begin(), decompressed.end());
	} else {
		limen::stl::vector<uint8_t> tempBuffer;
		if ( !limen::vfs::read( filename, tempBuffer ) ) {
			LIMEN_MSG_ERROR("Error: Could not open file: {}", filename);
			return false;
		}
		buffer.assign(tempBuffer.begin(), tempBuffer.end());
	}

	limen::stl::string expected = "";
	if ( hash != "" && (expected = limen::string::sha256( buffer )) != hash ) {
		LIMEN_MSG_ERROR("Error: Hash mismatch for file {}; expecting {}, got {}", filename, hash, expected);
	}
	return true;
}
bool limen::io::readAsBuffer( limen::stl::vector<uint8_t>& buffer, const limen::stl::string& _filename, const limen::stl::string& hash ) {
	buffer.clear();
	limen::stl::string filename = limen::io::normalize( _filename );
	limen::stl::string extension = limen::io::extension( filename );

	if ( extension == "gz" || extension == "lz4" ) {
		limen::io::decompress( buffer, filename );
	} else {
		if ( !limen::vfs::read( filename, buffer ) ) {
			LIMEN_MSG_ERROR("Error: Could not open file: {}", filename);
			return false;
		}
	}

	limen::stl::string expected = "";
	if ( !hash.empty() && (expected = limen::string::sha256( buffer )) != hash ) {
		LIMEN_MSG_ERROR("Error: Hash mismatch for file {}; expecting {}, got {}", filename, hash, expected);
	}
	return true;
}

bool limen::io::readAsBuffer( limen::stl::vector<uint8_t>& buffer, const limen::stl::string& _filename, size_t start, size_t len, const limen::stl::string& hash ) {
	buffer.clear();
	limen::stl::string filename = limen::io::normalize(_filename);
	limen::stl::string extension = limen::io::extension(filename);

	if ( extension == "gz" || extension == "lz4" ) {
		limen::io::decompress( buffer, filename, start, len );
	} else {
		if (!limen::vfs::readRange(filename, start, len, buffer)) {
			LIMEN_MSG_ERROR("Error: Could not open file range: {}", filename);
			return false;
		}
	}

	limen::stl::string expected;
	if ( !hash.empty() && (expected = limen::string::sha256( buffer )) != hash ) {
		LIMEN_MSG_ERROR("Error: Hash mismatch for file {}; expecting {}, got {}", filename, hash, expected);
		// should probably clear
	}
	return true;
}

bool limen::io::readAsBuffer( limen::stl::vector<uint8_t>& buffer,  const limen::stl::string& _filename, const limen::stl::vector<pod::Range>& ranges, const limen::stl::string& hash ) {
	buffer.clear();
	limen::stl::string filename = limen::io::normalize(_filename);
	limen::stl::string extension = limen::io::extension(filename);

	if ( extension == "gz" || extension == "lz4" ) {
		limen::io::decompress( buffer, filename, ranges );
	} else {
		if (!limen::vfs::readRanges(filename, ranges, buffer)) {
			LIMEN_MSG_ERROR("Error: Could not open file ranges: {}", filename);
			return false;
		}
	}

	limen::stl::string expected;
	if ( !hash.empty() && (expected = limen::string::sha256( buffer )) != hash ) {
		LIMEN_MSG_ERROR("Error: Hash mismatch for file {}; expecting {}, got {}", filename, hash, expected);
		// should probably clear
	}
	return true;
}

bool limen::io::readScatter( const limen::stl::string& filename, limen::stl::vector<pod::ScatterRequest>& requests ) {
	limen::vfs::Lock lock;

#if LIMEN_ENV_DREAMCAST
	const size_t THRESHOLD = 32 * 1024;
	const size_t COALESCE_GAP = 64 * 1024;
#else
	const size_t THRESHOLD = 16 * 1024 * 1024;
	const size_t COALESCE_GAP = 8 * 1024;
#endif

	limen::stl::string extension = limen::io::extension(filename);
	size_t fileSize = limen::io::size(filename);

	if ( 0 < fileSize && fileSize <= THRESHOLD ) {
		limen::stl::vector<uint8_t> fullBuffer;
		if ( extension == "gz" || extension == "lz4" ) limen::io::decompress(fullBuffer, filename);
		else limen::vfs::read(filename, fullBuffer);

		for ( auto& req : requests ) {
			if ( req.start < fullBuffer.size() ) {
				size_t copyLen = std::min(req.len, fullBuffer.size() - req.start);
				limen::stl::memcpy(req.dest, fullBuffer.data() + req.start, copyLen);
			}
		}
		return true;
	}

	if ( extension == "gz" ) return ext::zlib::decompressScatter(filename, requests);
	if ( extension == "lz4" ) return ext::lz4::decompressScatter(filename, requests);

	pod::File file = limen::vfs::open(filename);
	if ( !file ) return false;

	std::sort(requests.begin(), requests.end(), [](const pod::ScatterRequest& a, const pod::ScatterRequest& b) {
		return a.start < b.start;
	});

	size_t i = 0;
	size_t numRequests = requests.size();

	while ( i < numRequests ) {
		if ( requests[i].len == 0 ) {
			i++;
			continue;
		}

		size_t clusterStart = requests[i].start;
		size_t clusterEnd = requests[i].start + requests[i].len;
		size_t clusterStartIndex = i;

		while ( i + 1 < numRequests ) {
			size_t nextStart = requests[i + 1].start;
			size_t nextEnd = nextStart + requests[i + 1].len;

			if ( nextStart > clusterEnd && (nextStart - clusterEnd) > COALESCE_GAP ) {
				break;
			}

			clusterEnd = std::max(clusterEnd, nextEnd);
			i++;
		}

		size_t clusterSize = clusterEnd - clusterStart;
		if ( clusterSize <= 0 ) continue;
		if ( !file.seek(file.handle, clusterStart, SEEK_SET) ) continue;
		limen::stl::vector<uint8_t> clusterBuffer(clusterSize);

		size_t bytesRead = file.read(file.handle, clusterBuffer.data(), clusterSize);

		if ( bytesRead <= 0 ) continue;
		for ( size_t j = clusterStartIndex; j <= i; ++j ) {
			auto& req = requests[j];
			if ( req.start >= clusterStart && req.start < clusterStart + bytesRead ) {
				size_t offsetInCluster = req.start - clusterStart;
				size_t copyLen = std::min(req.len, bytesRead - offsetInCluster);
				limen::stl::memcpy(req.dest, clusterBuffer.data() + offsetInCluster, copyLen);
			}
		}
		i++;
	}

	file.close(file.handle);
	return true;
}


size_t limen::io::write( const limen::stl::string& filename, const void* buffer, size_t size ) {
	limen::stl::string extension = limen::io::extension( filename );
	if ( extension == "gz" || extension == "lz4" ) return limen::io::compress( filename, buffer, size );

	return limen::vfs::write( ::resolveURI( filename ), buffer, size ); // (where it was asked: not another of its name the renderer would read)
}

// indirection for different compression formats, currently only using zlib's gzFile shit
bool limen::io::decompress( limen::stl::vector<uint8_t>& buffer, const limen::stl::string& filename ) {
	limen::stl::string extension = limen::io::extension( filename );
	if ( extension == "gz" ) return ext::zlib::decompressFromFile( buffer, filename );
	if ( extension == "lz4" ) return ext::lz4::decompressFromFile( buffer, filename );
	LIMEN_MSG_ERROR("unsupported compression format requested: {}", extension);
	return false;
}
bool limen::io::decompress( limen::stl::vector<uint8_t>& buffer, const limen::stl::string& filename, size_t start, size_t len ) {
	limen::stl::string extension = limen::io::extension( filename );
	if ( extension == "gz" ) return ext::zlib::decompressFromFile( buffer, filename, start, len );
	if ( extension == "lz4" ) return ext::lz4::decompressFromFile( buffer, filename, start, len );
	LIMEN_MSG_ERROR("unsupported compression format requested: {}", extension);
	return false;
}
bool limen::io::decompress( limen::stl::vector<uint8_t>& buffer, const limen::stl::string& filename, const limen::stl::vector<pod::Range>& ranges ) {
	limen::stl::string extension = limen::io::extension( filename );
	if ( extension == "gz" ) return ext::zlib::decompressFromFile( buffer, filename, ranges );
	if ( extension == "lz4" ) return ext::lz4::decompressFromFile( buffer, filename, ranges );
	LIMEN_MSG_ERROR("unsupported compression format requested: {}", extension);
	return false;
}
size_t limen::io::compress( const limen::stl::string& filename, const void* buffer, size_t size ) {
	limen::stl::string extension = limen::io::extension( filename );
#if !LIMEN_ENV_DREAMCAST
	if ( extension == "gz" ) return ext::zlib::compressToFile( filename, buffer, size );
	if ( extension == "lz4" ) return ext::lz4::compressToFile( filename, buffer, size );
#endif
	LIMEN_MSG_ERROR("unsupported compression format requested: {}", extension);
	return 0;
}

limen::stl::string limen::io::hash( const limen::stl::string& filename ) {
	QUERY_CACHE( filename, limen::stl::string );
	return CACHE_QUERY(limen::string::sha256( limen::io::readAsBuffer( filename ) ));
}
bool limen::io::exists( const limen::stl::string& filename ) {
	QUERY_CACHE( filename, bool );
	return CACHE_QUERY(limen::vfs::exists( limen::io::resolveURI(filename) ));
}
size_t limen::io::mtime( const limen::stl::string& filename ) {
	return limen::vfs::mtime( limen::io::resolveURI(filename) ); // (not cached: it changes, and whatever watches a file for that asks again and again)
}
bool limen::io::mkdir( const limen::stl::string& filename ) {
	return limen::vfs::mkdir( limen::io::resolveURI(filename) );
}

limen::stl::string limen::io::assetType( const limen::stl::string& _filename ) {
	QUERY_CACHE( _filename, limen::stl::string );
	// remove .gz
	limen::stl::string filename = limen::string::replace( _filename, ".gz", "" );

	// grab filename and extension
	limen::stl::string basename = limen::io::filename( filename );
	limen::stl::string extension = limen::io::extension( filename );

	// a map does allocations, an if ladder is easy
	if ( basename == "graph.json" ) return CACHE_QUERY("model");
	if ( basename == "scene.json" ) return CACHE_QUERY("scene");
	if ( extension == "json" ) return CACHE_QUERY("entity");
	if ( extension == "png" ) return CACHE_QUERY("texture");
	if ( extension == "glb" ) return CACHE_QUERY("model");
	if ( extension == "gltf" ) return CACHE_QUERY("model");
	if ( extension == "graph" ) return CACHE_QUERY("model");
	if ( extension == "ogg" ) return CACHE_QUERY("audio");
	if ( extension == "wav" ) return CACHE_QUERY("audio");
	if ( extension == "spv" ) return CACHE_QUERY("shader");
	if ( extension == "lua" ) return CACHE_QUERY("script");
	return CACHE_QUERY("");
}

// to-do: map to above
limen::stl::string limen::io::assetScheme( const limen::stl::string& _filename ) {
	QUERY_CACHE( _filename, limen::stl::string );
	limen::stl::string filename = limen::string::replace( _filename, ".gz", "" );
	limen::stl::string basename = limen::io::filename( filename );
	limen::stl::string extension = limen::io::extension( filename );

	if ( basename == "graph.json" ) return CACHE_QUERY("mdl://");
	if ( basename == "scene.json" ) return CACHE_QUERY("scene://");
	if ( extension == "json" ) return CACHE_QUERY("ent://");
	if ( extension == "png" || extension == "dtex" ) return CACHE_QUERY("tex://");
	if ( extension == "glb" || extension == "gltf" || extension == "graph" ) return CACHE_QUERY("mdl://");
	if ( extension == "ogg" || extension == "wav" || extension == "adp" ) return CACHE_QUERY("snd://");
	if ( extension == "spv" ) return CACHE_QUERY("spv://");
	if ( extension == "lua" ) return CACHE_QUERY("lua://");

	return CACHE_QUERY("data://");
}

limen::stl::string limen::io::locate( const limen::stl::string& filename, const limen::stl::string& root ) {
	return ::resolveURI( filename, root );
}
limen::stl::string limen::io::resolveURI( const limen::stl::string& _filename, const limen::stl::string& _root ) {
	const bool dtex = limen::renderer::backend && limen::renderer::caps().dtex;
	QUERY_CACHE( _root + _filename + ( dtex ? "\n" : "" ), limen::stl::string ); // (what it found for the renderer that asked: another may draw by the next)
	return CACHE_QUERY(limen::io::preferred( ::resolveURI( _filename, _root ), dtex ));
}

limen::stl::string limen::io::preferred( const limen::stl::string& filename ) {
	return limen::io::preferred( filename, limen::renderer::backend && limen::renderer::caps().dtex );
}
// attempts to coerce files into a preferred one if it exists
limen::stl::string limen::io::preferred( const limen::stl::string& filename, bool dtex ) {
	QUERY_CACHE( filename + ( dtex ? "\n" : "" ), limen::stl::string );
	limen::stl::string compressionSuffix = "";
	if ( filename.ends_with(".gz") ) {
		compressionSuffix = ".gz";
	} else if ( filename.ends_with(".lz4") ) {
		compressionSuffix = ".lz4";
	}

	limen::stl::string cleanFilename = filename;
	if ( !compressionSuffix.empty() ) {
		cleanFilename = cleanFilename.substr(0, cleanFilename.length() - compressionSuffix.length());
	}

	auto extension = "." + limen::io::extension( cleanFilename );
	auto assetType = limen::io::assetType( extension );

	// a sound as this platform plays it, an image as the renderer draws it
#if LIMEN_ENV_DREAMCAST
	static const limen::stl::vector<limen::stl::string> AUDIO = { ".adp", ".wav", ".ogg" };
#else
	static const limen::stl::vector<limen::stl::string> AUDIO = { ".ogg", ".wav", ".adp" };
#endif
	static const limen::stl::vector<limen::stl::string> TEXTURE = { ".png", ".jpg", ".dtex" };
	static const limen::stl::vector<limen::stl::string> TEXTURE_DTEX = { ".dtex", ".png", ".jpg" };

	if ( assetType != "audio" && assetType != "texture" ) {
		return CACHE_QUERY(filename);
	}

	const auto& extensionList = assetType == "audio" ? AUDIO : dtex ? TEXTURE_DTEX : TEXTURE;
	limen::stl::string basePath = cleanFilename.substr(0, cleanFilename.length() - extension.length());

	for ( const auto& prefExt : extensionList ) {
		limen::stl::string candidatePath = ::resolveURI( basePath + prefExt + compressionSuffix );

		if ( limen::vfs::exists( candidatePath ) ) {
			return CACHE_QUERY(candidatePath);
		}
		limen::stl::string cachePath = limen::io::normalize( "cache://" + candidatePath );
		if ( limen::vfs::exists( cachePath ) ) {
			return CACHE_QUERY(cachePath);
		}
	}

	return CACHE_QUERY(filename);
}