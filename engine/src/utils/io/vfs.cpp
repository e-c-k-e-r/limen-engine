#if LIMEN_ENV_WINDOWS
	#include <limen/spec/windows.h> // (Win32's: windows.h, its clashing macros undone)
#endif
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/init/init.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/string/hash.h>
#include <limen/utils/math/hash.h>
#include <algorithm>
#include <climits>
#include <sys/stat.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/ext/lz4/lz4.h>

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_USE_KOS_FILE 1
#endif

#include <mutex>
#if LIMEN_USE_KOS_FILE
	#include <kos/fs.h>
	#include <kos/limits.h>
#else
	#include <filesystem>
#endif

namespace {
	// the mounts and KOS's file calls: a loader thread mounts and unmounts while others read through them
	// made on first use and never freed: other files' static initializers mount, and their destructors may read
	std::recursive_mutex& vfsMutex() { static auto* mutex = new std::recursive_mutex; return *mutex; }
}
void limen::vfs::lock() { ::vfsMutex().lock(); }
void limen::vfs::unlock() { ::vfsMutex().unlock(); }

#if LIMEN_USE_KOS_FILE
	struct Guard {
		file_t fd;
		explicit Guard(file_t f) : fd(f) {}
		~Guard() { if (fd != FILEHND_INVALID) fs_close(fd); }
		bool is_valid() const { return fd != FILEHND_INVALID; }
	};
#endif
namespace {
	// a disk file by stdio, 64-bit offsets (not fstream: iostreams' locales cost the Dreamcast a quarter of a megabyte)
	struct DiskFile {
		FILE* handle = NULL;
		DiskFile( const limen::stl::string& path, const char* mode ) : handle( fopen( path.c_str(), mode ) ) {}
		~DiskFile() { if ( handle ) fclose( handle ); }
		DiskFile( const DiskFile& ) = delete;
		DiskFile& operator=( const DiskFile& ) = delete;
		explicit operator bool() const { return handle != NULL; }
		bool seek( int64_t at, int whence = SEEK_SET ) {
		#if LIMEN_ENV_WINDOWS
			return _fseeki64( handle, at, whence ) == 0;
		#elif LIMEN_ENV_DREAMCAST
			return fseek( handle, (long) at, whence ) == 0;
		#else
			return fseeko( handle, (off_t) at, whence ) == 0;
		#endif
		}
		int64_t tell() {
		#if LIMEN_ENV_WINDOWS
			return _ftelli64( handle );
		#elif LIMEN_ENV_DREAMCAST
			return ftell( handle );
		#else
			return ftello( handle );
		#endif
		}
		// its size, read from the start after (-1: not one that can be measured)
		int64_t size() {
			if ( !this->seek( 0, SEEK_END ) ) return -1;
			const int64_t at = this->tell();
			this->seek( 0 );
			return at;
		}
		size_t read( void* to, size_t bytes ) { return bytes ? fread( to, 1, bytes, handle ) : 0; }
		size_t write( const void* from, size_t bytes ) { return bytes ? fwrite( from, 1, bytes, handle ) : 0; }
	};
}

limen::vfs::Lock::Lock() { limen::vfs::lock(); }
limen::vfs::Lock::~Lock() { limen::vfs::unlock(); }

pod::Mount* (*limen::vfs::container)( const limen::stl::string& prefix, const limen::stl::string& relative ) = NULL;

namespace {
	// a path inside a container file (`world.pack/graph.json`): the mount that reads it from the container, NULL when it is not inside one
	inline pod::Mount* containerFor( const limen::stl::string& prefix, const limen::stl::string& relative ) {
		return limen::vfs::container ? limen::vfs::container( prefix, relative ) : NULL;
	}

	inline bool valid_prefix( const pod::Mount& mount, const limen::stl::string& prefix, bool e = false ) {
		if ( e ) {
			if ( prefix.empty() ) {
				if ( !mount.prefix.empty() ) return false;
			} else {
				if ( mount.prefix != prefix ) return false;
			}
			return true;
		}

		if ( prefix.empty() && mount.priority < 0 ) return false;
		return prefix.empty() || mount.prefix == prefix;
	}

#if LIMEN_USE_KOS_FILE
	void ls_kos( const limen::stl::string& basePath, const limen::stl::string& currentSubDir, const limen::stl::string& extension, bool recursive, limen::stl::vector<limen::stl::string>& files ) {
		limen::vfs::Lock lock;
		limen::stl::string fullPath = basePath + currentSubDir;

		Guard guard(fs_open(fullPath.c_str(), O_DIR | O_RDONLY));
		if (!guard.is_valid()) return;

		const dirent_t* entry;
		while ( (entry = fs_readdir(guard.fd)) != nullptr ) {
			if (entry->name[0] == '.' && (entry->name[1] == '\0' || (entry->name[1] == '.' && entry->name[2] == '\0'))) {
				continue;
			}

			limen::stl::string fname = entry->name;
			limen::stl::string relPath = currentSubDir.empty() ? fname : currentSubDir + "/" + fname;
			bool isDir = (entry->size < 0) || (entry->attr & O_DIR);
			if ( isDir ) {
				if ( recursive ) {
					::ls_kos(basePath, relPath, extension, recursive, files);
				}
			} else {
				if (extension.empty() || fname.ends_with(extension)) {
					files.emplace_back(relPath);
				}
			}
		}
	}
#endif

	bool vfs_exists( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		#if LIMEN_USE_KOS_FILE
			Guard guard(fs_open(path.c_str(), O_RDONLY));
			return guard.is_valid();
		#else
			static thread_local struct stat buffer;
			return stat(path.c_str(), &buffer) == 0;
		#endif
	}

	size_t vfs_size( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		::DiskFile in( path, "rb" );
		if ( !in ) return 0;
		const int64_t size = in.size();
		return size < 0 ? 0 : (size_t) size;
	}

	size_t vfs_mtime( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		static thread_local struct stat buffer;
		if ( stat(path.c_str(), &buffer) != 0 ) return 0;
		return buffer.st_mtime;
	}

	bool vfs_read( pod::Mount& mount, const limen::stl::string& file, limen::stl::vector<uint8_t>& buffer ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		::DiskFile in( path, "rb" );
		if ( !in ) return false;
		const int64_t len = in.size();
		if ( len < 0 ) return false;
		buffer.resize( (size_t) len );
		buffer.resize( in.read( buffer.data(), buffer.size() ) );
		return true;
	}

	size_t vfs_write( pod::Mount& mount, const limen::stl::string& file, const void* buffer, size_t size ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
	#if !LIMEN_USE_KOS_FILE
		// (into a folder that is not there yet: created)
		std::error_code error;
		const auto parent = std::filesystem::path( path.c_str() ).parent_path();
		if ( !parent.empty() ) std::filesystem::create_directories( parent, error );
	#endif
		::DiskFile output( path, "wb" );
		if ( !output ) return 0;
		return output.write( buffer, size );
	}

	limen::stl::vector<limen::stl::string> vfs_list( pod::Mount& mount, const limen::stl::string& dir, const limen::stl::string& extension = "", bool recursive = false ) {
		limen::vfs::Lock lock;
		limen::stl::vector<limen::stl::string> files;
		limen::stl::string path = mount.path + dir;

	#if LIMEN_USE_KOS_FILE
		if ( !path.ends_with("/") ) path += "/";
		::ls_kos( path, "", extension, recursive, files );
	#else
		if ( !std::filesystem::exists(path) ) return files;

		auto process_entry = [&](const auto& entry) {
			if ( entry.is_regular_file() ) {
				limen::stl::string fname = entry.path().filename().string();
				if ( extension.empty() || fname.ends_with(extension) ) {
					limen::stl::string relPath = entry.path().string().substr(mount.path.length());
					std::replace(relPath.begin(), relPath.end(), '\\', '/');
					files.emplace_back(relPath);
				}
			}
		};

		if ( recursive ) {
			for ( const auto& entry : std::filesystem::recursive_directory_iterator(path) ) process_entry(entry);
		} else {
			for ( const auto& entry : std::filesystem::directory_iterator(path) ) process_entry(entry);
		}
	#endif
		return files;
	}

	bool vfs_mkdir( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		#if LIMEN_ENV_DREAMCAST
			return false;
		#else
			std::error_code error;
			std::filesystem::create_directories( path, error );
			return !error && std::filesystem::is_directory( path, error );
		#endif
	}

	bool vfs_remove( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		#if LIMEN_ENV_DREAMCAST
			return false;
		#else
			std::error_code error;
			return std::filesystem::is_regular_file( path, error ) && std::filesystem::remove( path, error ) && !error;
		#endif
	}

	bool vfs_readRange( pod::Mount& mount, const limen::stl::string& file, size_t start, size_t len, limen::stl::vector<uint8_t>& buffer ) {
	#if LIMEN_USE_KOS_FILE
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;

		Guard guard(fs_open(path.c_str(), O_RDONLY));
		if (!guard.is_valid()) return false;

		if (fs_seek(guard.fd, start, SEEK_SET) < 0) return false;

		buffer.resize(len);
		ssize_t readBytes = fs_read(guard.fd, buffer.data(), len);

		if (readBytes < 0) {
			buffer.clear();
			return false;
		}
		buffer.resize(static_cast<size_t>(readBytes));
		return true;
	#else
		limen::stl::string path = mount.path + file;
		::DiskFile in( path, "rb" );
		if ( !in ) return false;
		buffer.resize( len );
		buffer.resize( in.seek( (int64_t) start ) ? in.read( buffer.data(), len ) : 0 );
		return true;
	#endif
	}

	bool vfs_readRanges( pod::Mount& mount, const limen::stl::string& file, const limen::stl::vector<pod::Range>& ranges, limen::stl::vector<uint8_t>& buffer ) {
	#if LIMEN_USE_KOS_FILE
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;

		Guard guard(fs_open(path.c_str(), O_RDONLY));
		if (!guard.is_valid()) return false;

		size_t totalBytes = 0;
		for (const auto& r : ranges) totalBytes += r.len;
		buffer.resize(totalBytes);

		size_t currentOffset = 0;
		for (const auto& r : ranges) {
			if (fs_seek(guard.fd, r.start, SEEK_SET) < 0) continue;
			ssize_t readBytes = fs_read(guard.fd, buffer.data() + currentOffset, r.len);
			if (readBytes > 0) {
				currentOffset += readBytes;
			}
		}
		buffer.resize(currentOffset);
		return true;
	#else
		limen::stl::string path = mount.path + file;
		::DiskFile in( path, "rb" );
		if ( !in ) return false;

		size_t totalBytes = 0;
		for (const auto& r : ranges) totalBytes += r.len;
		buffer.resize(totalBytes);

		size_t currentOffset = 0;
		for (const auto& r : ranges) {
			if ( !in.seek( (int64_t) r.start ) ) continue;
			currentOffset += in.read( buffer.data() + currentOffset, r.len );
		}
		buffer.resize(currentOffset);
		return true;
	#endif
	}

	bool vfs_stream( pod::Mount& mount, const limen::stl::string& file, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size)> callback ) {
	#if LIMEN_USE_KOS_FILE
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;

		Guard guard(fs_open(path.c_str(), O_RDONLY));
		if (!guard.is_valid()) return false;

		limen::stl::vector<uint8_t> buffer(chunkSize);
		while (true) {
			ssize_t bytesRead = fs_read(guard.fd, buffer.data(), chunkSize);
			if (bytesRead <= 0) break;

			if (!callback(buffer.data(), bytesRead)) break;

			thd_pass();
		}
		return true;
	#else
		limen::stl::string path = mount.path + file;
		::DiskFile in( path, "rb" );
		if ( !in ) return false;

		limen::stl::vector<uint8_t> buffer(chunkSize);
		while ( true ) {
			const size_t bytesRead = in.read( buffer.data(), chunkSize );
			if ( bytesRead == 0 ) break;
			if ( !callback(buffer.data(), bytesRead) ) break;
		}
		return true;
	#endif
	}

	size_t disk_file_read(void* handle, void* buffer, size_t bytes) {
		limen::vfs::Lock lock;
		return fread(buffer, 1, bytes, (FILE*)handle);
	}

	size_t disk_file_stream(void* handle, void* buffer, size_t bytes, size_t chunkSize) {
		limen::vfs::Lock lock;
	#if LIMEN_USE_KOS_FILE
		if ( bytes > chunkSize ) {
			uint8_t* destPtr = reinterpret_cast<uint8_t*>(buffer);
			size_t remaining = bytes;
			size_t totalRead = 0;

			while ( remaining > 0 ) {
				size_t toRead = std::min(remaining, chunkSize);
				size_t bytesRead = fread(destPtr, 1, toRead, (FILE*)handle);
				if ( bytesRead == 0 ) break;

				destPtr += bytesRead;
				remaining -= bytesRead;
				totalRead += bytesRead;

				thd_pass();
			}
			return totalRead;
		}
	#endif
		return fread(buffer, 1, bytes, (FILE*)handle);
	}

	bool disk_file_seek(void* handle, long offset, int origin) {
		limen::vfs::Lock lock;
		return fseek((FILE*)handle, offset, origin) == 0;
	}

	size_t disk_file_tell(void* handle) {
		limen::vfs::Lock lock;
		return ftell((FILE*)handle);
	}

	void disk_file_close(void* handle) {
		limen::vfs::Lock lock;
		if (handle) fclose((FILE*)handle);
	}

	pod::File vfs_open( pod::Mount& mount, const limen::stl::string& file ) {
		limen::vfs::Lock lock;
		limen::stl::string path = mount.path + file;
		FILE* f = fopen(path.c_str(), "rb");
		if ( !f ) return pod::File{};

		return pod::File{
			.handle = f,
			.read = disk_file_read,
			.stream = disk_file_stream,
			.seek = disk_file_seek,
			.tell = disk_file_tell,
			.close = disk_file_close
		};
	}

	struct FallbackFileState {
		pod::Mount* mount;
		limen::stl::string relativePath;
		size_t offset = 0;
		size_t totalSize = 0;

		FallbackFileState(pod::Mount* m, const limen::stl::string& path, size_t size)
			: mount(m), relativePath(path), totalSize(size) {}
	};

	size_t fallback_file_read(void* handle, void* buffer, size_t bytes) {
		limen::vfs::Lock lock;
		auto* state = static_cast<FallbackFileState*>(handle);
		if (!state || !state->mount || !state->mount->readRange) return 0;

		size_t bytesLeft = state->totalSize - state->offset;
		size_t toRead = std::min(bytes, bytesLeft);
		if (toRead == 0) return 0;

		limen::stl::vector<uint8_t> tempBuffer;
		if (state->mount->readRange(*state->mount, state->relativePath, state->offset, toRead, tempBuffer)) {
			limen::stl::memcpy(buffer, tempBuffer.data(), tempBuffer.size());
			state->offset += tempBuffer.size();
			return tempBuffer.size();
		}
		return 0;
	}

	size_t fallback_file_stream(void* handle, void* buffer, size_t bytes, size_t chunkSize) {
		return ::fallback_file_read(handle, buffer, bytes);
	}

	bool fallback_file_seek(void* handle, long offset, int origin) {
		limen::vfs::Lock lock;
		auto* state = static_cast<FallbackFileState*>(handle);
		if (!state) return false;

		long long targetOffset = 0;
		if (origin == SEEK_SET) targetOffset = offset;
		else if (origin == SEEK_CUR) targetOffset = (long long)state->offset + offset;
		else if (origin == SEEK_END) targetOffset = (long long)state->totalSize + offset;

		state->offset = std::clamp(targetOffset, 0LL, (long long)state->totalSize);
		return true;
	}

	size_t fallback_file_tell(void* handle) {
		auto* state = static_cast<FallbackFileState*>(handle);
		return state ? state->offset : 0;
	}

	void fallback_file_close(void* handle) {
		delete static_cast<FallbackFileState*>(handle);
	}

	// a disk mount at a point under its prefix: a path is the folder's from the point on, else not the mount's
	struct FolderPoint { limen::stl::string point; };
	bool within( const pod::Mount& mount, const limen::stl::string& path, limen::stl::string& out ) {
		const auto& point = limen::userdata::get<FolderPoint>( mount.userdata ).point;
		limen::stl::string relative = path;
		for ( size_t at; ( at = relative.find( "//" ) ) != limen::stl::string::npos; ) relative.erase( at, 1 );
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		if ( relative.compare( 0, point.size(), point ) == 0 ) { out = relative.substr( point.size() ); return true; }
		if ( relative + "/" == point ) { out.clear(); return true; }
		return false;
	}
	bool point_exists( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_exists( mount, in ); }
	size_t point_size( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) ? ::vfs_size( mount, in ) : 0; }
	size_t point_mtime( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) ? ::vfs_mtime( mount, in ) : 0; }
	bool point_read( pod::Mount& mount, const limen::stl::string& file, limen::stl::vector<uint8_t>& buffer ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_read( mount, in, buffer ); }
	size_t point_write( pod::Mount& mount, const limen::stl::string& file, const void* buffer, size_t size ) { limen::stl::string in; return ::within( mount, file, in ) ? ::vfs_write( mount, in, buffer, size ) : 0; }
	bool point_mkdir( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_mkdir( mount, in ); }
	bool point_remove( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_remove( mount, in ); }
	bool point_stream( pod::Mount& mount, const limen::stl::string& file, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size)> callback ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_stream( mount, in, chunkSize, callback ); }
	pod::File point_open( pod::Mount& mount, const limen::stl::string& file ) { limen::stl::string in; return ::within( mount, file, in ) ? ::vfs_open( mount, in ) : pod::File{}; }
	bool point_readRange( pod::Mount& mount, const limen::stl::string& file, size_t start, size_t len, limen::stl::vector<uint8_t>& buffer ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_readRange( mount, in, start, len, buffer ); }
	bool point_readRanges( pod::Mount& mount, const limen::stl::string& file, const limen::stl::vector<pod::Range>& ranges, limen::stl::vector<uint8_t>& buffer ) { limen::stl::string in; return ::within( mount, file, in ) && ::vfs_readRanges( mount, in, ranges, buffer ); }
	// listed as under the prefix, the point first
	limen::stl::vector<limen::stl::string> point_list( pod::Mount& mount, const limen::stl::string& dir, const limen::stl::string& extension, bool recursive ) {
		limen::stl::string in;
		if ( !::within( mount, dir, in ) ) return {};
		auto files = ::vfs_list( mount, in, extension, recursive );
		const auto& point = limen::userdata::get<FolderPoint>( mount.userdata ).point;
		for ( auto& file : files ) file = point + file;
		return files;
	}
	// the mount answers for a path: a point mount only under its point
	bool covers( const pod::Mount& mount, const limen::stl::string& relative ) {
		limen::stl::string in;
		return mount.exists != ::point_exists || ::within( mount, relative, in );
	}
	// where a path the mount answers is on disk
	limen::stl::string onDisk( const pod::Mount& mount, const limen::stl::string& relative ) {
		limen::stl::string in;
		return mount.exists == ::point_exists && ::within( mount, relative, in ) ? mount.path + in : mount.path + relative;
	}
}

limen::vfs::Mount::~Mount() {
	if ( temp ) limen::vfs::unmount( hash );
}

pod::Mount limen::vfs::createDiskMount( const limen::stl::string& uri, int priority, const limen::stl::string& point ) {
	limen::stl::string prefix;
	limen::stl::string path;
	limen::io::splitUri( uri, prefix, path );
	if ( !path.empty() && path.back() != '/' && path.back() != '\\' ) path += '/';

	if ( !point.empty() ) {
		limen::stl::string at = point;
		while ( !at.empty() && at.front() == '/' ) at.erase( 0, 1 );
		if ( !at.empty() && at.back() != '/' ) at += '/';
		pod::Mount mount{
			.prefix = prefix,
			.path = path,
			.priority = priority,
			.exists = ::point_exists,
			.size = ::point_size,
			.mtime = ::point_mtime,
			.read = ::point_read,
			.write = ::point_write,
			.mkdir = ::point_mkdir,
			.remove = ::point_remove,
			.stream = ::point_stream,
			.open = ::point_open,
			.list = ::point_list,
			.readRange = ::point_readRange,
			.readRanges = ::point_readRanges,
		};
		mount.userdata = limen::userdata::create<::FolderPoint>( ::FolderPoint{ at } );
		return mount;
	}
	return pod::Mount{
		.prefix = prefix,
		.path = path,
		.priority = priority,
		.exists = ::vfs_exists,
		.size = ::vfs_size,
		.mtime = ::vfs_mtime,
		.read = ::vfs_read,
		.write = ::vfs_write,
		.mkdir = ::vfs_mkdir,
		.remove = ::vfs_remove,
		.stream = ::vfs_stream,
		.open = ::vfs_open,
		.list = ::vfs_list,
		.readRange = ::vfs_readRange,
		.readRanges = ::vfs_readRanges,
	};
}

limen::stl::vector<pod::Mount> limen::vfs::mounts;
namespace {
	// the highest priority first, of one priority the first mounted (under the lock)
	void order() {
		std::stable_sort( limen::vfs::mounts.begin(), limen::vfs::mounts.end(), [](const pod::Mount& a, const pod::Mount& b) {
			return a.priority != b.priority ? a.priority > b.priority : a.sequence < b.sequence;
		});
	}
}

limen::vfs::Mount limen::vfs::mount( const pod::Mount& mount, bool temp ) {
	size_t hash = {};
	limen::hash( hash, mount.prefix, mount.path );
	limen::vfs::Lock lock;

	for ( const auto& m : mounts ) {
		size_t hash2 = {};
		limen::hash( hash2, m.prefix, m.path );
		if ( hash == hash2 ) return limen::vfs::Mount{ hash, nullptr, false };
	}

	static uint64_t mounted = 0;
	mounts.emplace_back( mount );
	if ( !mounts.back().owner ) mounts.back().owner = limen::init::current().id; // (whose it is: an addon's, as it opens)
	mounts.back().sequence = ++mounted;
	::order();

	return limen::vfs::Mount{ hash, &mount, temp };
}
bool limen::vfs::setPriority( const limen::vfs::Mount& mount, int priority ) {
	limen::vfs::Lock lock;
	auto it = std::find_if( mounts.begin(), mounts.end(), [&](const pod::Mount& m) {
		size_t hash = {};
		limen::hash( hash, m.prefix, m.path );
		return hash == mount.hash;
	});
	if ( it == mounts.end() ) return false;
	if ( it->priority == priority ) return true;
	it->priority = priority;
	::order();
	return true;
}

namespace {
	// takes a mount out with what it holds (its own: a mount moved over by remove_if keeps a copy of the userdata of the one after it)
	void dropMount( limen::stl::vector<pod::Mount>::iterator it ) {
		if ( it->userdata.len ) limen::userdata::destroy( it->userdata );
		limen::vfs::mounts.erase( it );
	}
}
bool limen::vfs::unmount( size_t hash ) {
	limen::vfs::Lock lock;
	auto it = std::find_if( mounts.begin(), mounts.end(), [&](const pod::Mount& m) {
		size_t hash2 = {};
		limen::hash( hash2, m.prefix, m.path );
		return hash == hash2;
	});
	if ( it == mounts.end() ) return false;
	::dropMount( it );
	return true;
}

bool limen::vfs::unmount( const limen::vfs::Mount& mount ) {
	return limen::vfs::unmount( mount.hash );
}

bool limen::vfs::unmount( const limen::stl::string& prefix, const limen::stl::string& base ) {
	limen::stl::string cleanBase = base;
	if ( !cleanBase.empty() && cleanBase.back() != '/' && cleanBase.back() != '\\' ) cleanBase += '/';

	size_t hash = {};
	limen::hash( hash, prefix, cleanBase );

	limen::vfs::Lock lock;
	if ( limen::vfs::unmount( hash ) ) return true;

	auto it = std::find_if( mounts.begin(), mounts.end(), [&](const pod::Mount& m) {
		return m.prefix == prefix && m.path == cleanBase;
	});
	if ( it == mounts.end() ) return false;
	::dropMount( it );
	return true;
}
size_t limen::vfs::forget( const std::function<bool( const void* )>& in ) {
	limen::vfs::Lock lock;
	size_t count = 0;
	for ( size_t at = mounts.size(); at-- > 0; ) {
		const auto& m = mounts[at];
		const void* code[] = { (const void*) m.exists, (const void*) m.size, (const void*) m.mtime, (const void*) m.read, (const void*) m.write, (const void*) m.mkdir,
			(const void*) m.remove, (const void*) m.stream, (const void*) m.open, (const void*) m.list, (const void*) m.readRange, (const void*) m.readRanges, (const void*) m.format };
		if ( std::none_of( std::begin( code ), std::end( code ), [&]( const void* fn ){ return fn && in( fn ); } ) ) continue;
		::dropMount( mounts.begin() + at );
		++count;
	}
	return count;
}

bool limen::vfs::exists( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->exists( *c, relative );

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.exists( mount, relative ) ) return true;
	}
	return false;
}

limen::stl::vector<limen::stl::string> limen::vfs::list( const limen::stl::string& path, const limen::stl::string& extension, bool recursive ) {
	limen::stl::vector<limen::stl::string> results;
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);

	if ( !relative.empty() && relative.back() != '/' ) relative += '/';
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->list( *c, relative, extension, recursive );

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.list ) continue;
		auto files = mount.list( mount, relative, extension, recursive );
		results.insert(results.end(), files.begin(), files.end());
	}
	return results;
}

bool limen::vfs::mkdir( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( ::containerFor( prefix, relative ) ) return false; // (read only)

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix, true ) ) continue;
		if ( mount.mkdir && mount.mkdir( mount, relative ) ) return true;
	}
	return false;
}

bool limen::vfs::remove( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( ::containerFor( prefix, relative ) ) return false; // (read only)

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix, true ) ) continue;
		if ( mount.remove && mount.remove( mount, relative ) ) return true;
	}
	return false;
}

size_t limen::vfs::size( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->exists( *c, relative ) ? c->size( *c, relative ) : 0;

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.size && mount.exists( mount, relative ) ) return mount.size( mount, relative );
	}
	return 0;
}

size_t limen::vfs::mtime( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->mtime( *c, relative );

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.mtime && mount.exists( mount, relative ) ) return mount.mtime( mount, relative );
	}
	return 0;
}

bool limen::vfs::read( const limen::stl::string& path, limen::stl::vector<uint8_t>& buffer ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->read( *c, relative, buffer );

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.exists( mount, relative ) && mount.read( mount, relative, buffer ) ) return true;
	}
	return false;
}

size_t limen::vfs::write( const limen::stl::string& path, const void* buffer, size_t size ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( ::containerFor( prefix, relative ) ) return 0; // (read only)

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix, true ) ) continue;
		if ( !mount.write ) continue;
		size_t written = mount.write( mount, relative, buffer, size );
		if ( written > 0 ) return written;
	}
	return 0;
}

size_t limen::vfs::write( const limen::stl::string& path, limen::stl::vector<uint8_t>& buffer ) {
	return limen::vfs::write( path, buffer.data(), buffer.size() );
}

bool limen::vfs::readRange( const limen::stl::string& path, size_t start, size_t len, limen::stl::vector<uint8_t>& buffer ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->readRange( *c, relative, start, len, buffer );
	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.exists( mount, relative ) ) continue;
		if ( mount.readRange ) return mount.readRange( mount, relative, start, len, buffer );
		if ( !mount.read ) continue;

		limen::stl::vector<uint8_t> fullBuffer;
		if ( !mount.read( mount, relative, fullBuffer ) ) continue;

		if ( start < fullBuffer.size() ) {
			size_t actualLen = std::min(len, fullBuffer.size() - start);
			buffer.assign(fullBuffer.begin() + start, fullBuffer.begin() + start + actualLen);
		} else {
			buffer.clear();
		}
		return true;
	}
	return false;
}

bool limen::vfs::readRanges( const limen::stl::string& path, const limen::stl::vector<pod::Range>& ranges, limen::stl::vector<uint8_t>& buffer ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->readRanges( *c, relative, ranges, buffer );
	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.exists( mount, relative ) ) continue;
		if ( mount.readRanges ) return mount.readRanges( mount, relative, ranges, buffer );
		if ( !mount.read ) continue;

		limen::stl::vector<uint8_t> fullBuffer;
		if ( !mount.read( mount, relative, fullBuffer ) ) continue;

		size_t totalBytes = 0;
		for ( const auto& r : ranges ) {
			if ( r.start < fullBuffer.size() ) {
				totalBytes += std::min(r.len, fullBuffer.size() - r.start);
			}
		}

		buffer.clear();
		buffer.reserve(totalBytes);

		for ( const auto& r : ranges ) {
			if ( r.start < fullBuffer.size() ) {
				size_t actualLen = std::min(r.len, fullBuffer.size() - r.start);
				buffer.insert(buffer.end(), fullBuffer.begin() + r.start, fullBuffer.begin() + r.start + actualLen);
			}
		}
		return true;
	}
	return false;
}

limen::stl::string limen::vfs::format( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->format && c->exists( *c, relative ) ? c->format( *c, relative ) : "";
	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.exists( mount, relative ) ) continue;
		return mount.format ? mount.format( mount, relative ) : "";
	}
	return "";
}

bool limen::vfs::stream( const limen::stl::string& path, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size)> callback ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) {
		limen::stl::vector<uint8_t> whole;
		if ( !c->read( *c, relative, whole ) ) return false;
		for ( size_t offset = 0; offset < whole.size(); offset += chunkSize ) if ( !callback( whole.data() + offset, std::min( chunkSize, whole.size() - offset ) ) ) break;
		return true;
	}
	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.exists( mount, relative ) ) continue;
		if ( mount.stream ) return mount.stream( mount, relative, chunkSize, callback );

		if ( !mount.read ) continue;

		limen::stl::vector<uint8_t> fullBuffer;
		if ( !mount.read( mount, relative, fullBuffer ) ) continue;

		size_t offset = 0;
		size_t totalSize = fullBuffer.size();

		while ( offset < totalSize ) {
			size_t currentChunkSize = std::min(chunkSize, totalSize - offset);
			if ( !callback(fullBuffer.data() + offset, currentChunkSize) ) break;
			offset += currentChunkSize;
		}
		return true;
	}
	return false;
}

pod::File limen::vfs::open( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) {
		if ( !c->exists( *c, relative ) ) return pod::File{};
		return pod::File{
			.handle = new FallbackFileState( c, relative, c->size( *c, relative ) ),
			.read = fallback_file_read,
			.stream = fallback_file_stream,
			.seek = fallback_file_seek,
			.tell = fallback_file_tell,
			.close = fallback_file_close
		};
	}

	limen::vfs::Lock lock;
	for ( auto& mount : mounts ) {
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.open ) {
			pod::File file = mount.open( mount, relative );
			if ( file ) return file;
		}
		if ( !mount.exists || !mount.exists(mount, relative) ) continue;
		if ( !mount.readRange || !mount.size ) continue;

		auto* state = new FallbackFileState(&mount, relative, mount.size(mount, relative));

		return pod::File{
			.handle = state,
			.read = fallback_file_read,
			.stream = fallback_file_stream,
			.seek = fallback_file_seek,
			.tell = fallback_file_tell,
			.close = fallback_file_close
		};
	}
	return pod::File{};
}

namespace {
	// the mount a path is read from: the first that has it, else (it is not anywhere yet) the first its prefix is; under the lock
	// a folder on disk where the mount answers (a read only overlay's folder is not its own: the base's is)
	bool folderOf( const pod::Mount& mount, const limen::stl::string& relative ) {
	#if LIMEN_USE_KOS_FILE
		return relative.empty() || relative.back() == '/';
	#else
		return relative.empty() || ( mount.exists == ::vfs_exists && std::filesystem::is_directory( ::onDisk( mount, relative ).c_str() ) );
	#endif
	}
	// the mount a path is on: the first that has it, a read only overlay only for a file; else the first that takes writes, else the first
	const pod::Mount* mountOf( const limen::stl::string& prefix, const limen::stl::string& relative ) {
		const pod::Mount* first = NULL, * writable = NULL;
		for ( auto& mount : limen::vfs::mounts ) {
			if ( prefix.empty() && mount.priority < 0 ) continue;
			if ( !::valid_prefix( mount, prefix ) || !::covers( mount, relative ) ) continue;
			if ( !first ) first = &mount;
			if ( !writable && mount.write ) writable = &mount;
			if ( mount.exists && mount.exists( mount, relative ) && ( mount.write || !::folderOf( mount, relative ) ) ) return &mount;
		}
		return writable ? writable : first;
	}
}

limen::stl::string limen::vfs::resolveBase( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->path + relative;
	limen::vfs::Lock lock;
	const auto* mount = ::mountOf( prefix, relative );
	return mount ? ::onDisk( *mount, relative ) : path;
}

uint64_t limen::vfs::ownerOf( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->owner;
	limen::vfs::Lock lock;
	const auto* mount = ::mountOf( prefix, relative );
	return mount && mount->exists && mount->exists( const_cast<pod::Mount&>( *mount ), relative ) ? mount->owner : 0;
}
int limen::vfs::priorityOf( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->exists( *c, relative ) ? c->priority : INT_MIN;
	limen::vfs::Lock lock;
	for ( auto& mount : limen::vfs::mounts ) {
		if ( prefix.empty() && mount.priority < 0 ) continue;
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( mount.exists && mount.exists( mount, relative ) ) return mount.priority;
	}
	return INT_MIN;
}

size_t limen::vfs::mountOf( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	limen::vfs::Lock lock;
	for ( auto& mount : limen::vfs::mounts ) {
		if ( prefix.empty() && mount.priority < 0 ) continue;
		if ( !::valid_prefix( mount, prefix ) ) continue;
		if ( !mount.exists || !mount.exists( mount, relative ) ) continue;
		size_t hash = {};
		limen::hash( hash, mount.prefix, mount.path );
		return hash;
	}
	return 0;
}
bool limen::vfs::isPhysical( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri(path, prefix, relative);
	if ( auto* c = ::containerFor( prefix, relative ) ) return c->exists == ::vfs_exists;
	limen::vfs::Lock lock;
	const auto* mount = ::mountOf( prefix, relative );
	return mount && ( mount->exists == ::vfs_exists || mount->exists == ::point_exists );
}

limen::stl::vector<limen::vfs::Scheme> limen::vfs::schemes = {
	{ "mdl://", "models" },
	{ "scene://", "scenes" },
	{ "ent://", "entities" },
	{ "tex://", "materials" },
	{ "snd://", "sounds" },
	{ "spv://", "shaders" },
	{ "lua://", "scripts" },
	{ "data://", "" },
};

limen::stl::string limen::vfs::layoutOf( const limen::stl::string& path ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri( path, prefix, relative );
	for ( const auto& scheme : schemes ) {
		if ( scheme.prefix != prefix ) continue;
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		return limen::io::normalize( scheme.folder.empty() ? relative : scheme.folder + "/" + relative );
	}
	return "";
}
limen::stl::string limen::vfs::uriOf( const limen::stl::string& layout ) {
	const Scheme* root = NULL;
	for ( const auto& scheme : schemes ) {
		if ( scheme.folder.empty() ) { root = &scheme; continue; }
		if ( layout.compare( 0, scheme.folder.size() + 1, scheme.folder + "/" ) == 0 ) return scheme.prefix + layout.substr( scheme.folder.size() + 1 );
	}
	return root ? root->prefix + layout : layout;
}

limen::stl::vector<limen::vfs::Mount> limen::vfs::mountRoot( const limen::stl::string& root, int priority, bool temp, bool overlay ) {
	limen::stl::vector<limen::vfs::Mount> mounted;
	mounted.reserve( schemes.size() ); // (a handle copied as the vector grows would unmount a temporary one)
	const limen::stl::string base = root.empty() || root.back() == '/' ? root : root + "/";
	for ( const auto& scheme : schemes ) {
		auto disk = limen::vfs::createDiskMount( scheme.prefix + base + scheme.folder, scheme.folder.empty() ? priority - 50 : priority );
		if ( overlay ) disk.write = nullptr, disk.mkdir = nullptr, disk.remove = nullptr;
		mounted.emplace_back( limen::vfs::mount( disk ) );
		mounted.back().temp = temp; // (a temporary handle is copied in and destroyed: it would unmount it)
	}
	return mounted;
}

#if LIMEN_ENV_DREAMCAST
	#define VFS_BASE "/cd/"
	#define VFS_USER "/cd/" // (nothing is written: what the disc was staged with, its cache)
#else
	#define VFS_BASE "./data/"
	#define VFS_USER "./user/"
#endif

// sys:// is the filesystem itself, on unix the mount's base has to be `/` or lookups go relative to the cwd
#if LIMEN_ENV_WINDOWS
LIMEN_VFS_MOUNT_CPP( limen::vfs::createDiskMount, "sys://", 999 );
#else
LIMEN_VFS_MOUNT_CPP( limen::vfs::createDiskMount, "sys:///", 999 );
#endif
// what is shipped (read only), as `schemes` lays it out; addons and packs mount over it the same way
namespace {
	static limen::init::Registration VFS_BASE_ROOT( []{ limen::vfs::mountRoot( VFS_BASE, 100 ); } );
}
// what the engine writes: its cache, logs, screenshots, saves, recorded demos, the user's settings
LIMEN_VFS_MOUNT_CPP( limen::vfs::createDiskMount, "user://" VFS_USER, 100 );
LIMEN_VFS_MOUNT_CPP( limen::vfs::createDiskMount, "", 0 );


namespace {
	pod::Mount* find_physical_cache_mount() {
		for ( auto& m : limen::vfs::mounts ) {
			if ( m.prefix.starts_with("$") ) {
				return &m;
			}
		}
		return nullptr;
	}

	limen::stl::string cached_path( const limen::stl::string& path ) {
		size_t last_slash = path.find_last_of('/');
		size_t name_start = (last_slash == limen::stl::string::npos) ? 0 : last_slash + 1;

		size_t first_dot = path.find('.', name_start);

		limen::stl::string p = path;
		limen::stl::string ext = "";

		if (first_dot != limen::stl::string::npos) {
			p = path.substr(0, first_dot);
			ext = path.substr(first_dot + 1);
		}

		auto hash = limen::algo::fnv1a<uint32_t>( p );

		if ( ext.empty() ) return FMT_FORMAT("{}", hash);
		return FMT_FORMAT("{}.{}", hash, ext);
	}

	bool cache_exists( pod::Mount& mount, const limen::stl::string& file ) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->exists ) return false;

		return phys->exists( *phys, cached_path( file ) );
	}

	size_t cache_size( pod::Mount& mount, const limen::stl::string& file ) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->size ) return 0;

		return phys->size( *phys, cached_path( file ) );
	}

	size_t cache_mtime(pod::Mount& mount, const limen::stl::string& file) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->mtime ) return 0;

		return phys->mtime( *phys, cached_path( file ) );
	}

	bool cache_read(pod::Mount& mount, const limen::stl::string& file, limen::stl::vector<uint8_t>& buffer) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->read ) return false;

		return phys->read( *phys, cached_path( file ), buffer );
	}

	size_t cache_write( pod::Mount& mount, const limen::stl::string& file, const void* buffer, size_t size ) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->write ) return 0;

		return phys->write( *phys, cached_path( file ), buffer, size );
	}

	pod::File cache_open( pod::Mount& mount, const limen::stl::string& file ) {
		auto* phys = find_physical_cache_mount();
		if ( !phys || !phys->open ) return {};

		return phys->open( *phys, cached_path( file ) );
	}

	pod::Mount createCacheMount( const limen::stl::string& uri, int priority) {
		limen::stl::string prefix;
		limen::stl::string path;
		limen::io::splitUri( uri, prefix, path );

		return pod::Mount{
			.prefix = prefix,
			.path = path,
			.priority = priority,
			.exists = ::cache_exists,
			.size = ::cache_size,
			.mtime = ::cache_mtime,
			.read = ::cache_read,
			.write = ::cache_write,
			.open = ::cache_open,
		};
	}
}

LIMEN_VFS_MOUNT_CPP( ::createCacheMount, "cache://", 2000 );
LIMEN_VFS_MOUNT_CPP( limen::vfs::createDiskMount, "$://" VFS_USER "cache", -1000 );