#pragma once

#include <uf/config.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/userdata/userdata.h>
#include <functional>

namespace pod {
	struct Range;

	struct File {
		void* handle = nullptr;

		size_t (*read)(void* handle, void* buffer, size_t bytes) = nullptr;
		size_t (*stream)(void* handle, void* buffer, size_t bytes, size_t chunkSize) = nullptr;
		bool   (*seek)(void* handle, long offset, int origin) = nullptr;
		size_t (*tell)(void* handle) = nullptr;
		void   (*close)(void* handle) = nullptr;

		operator bool() const { return handle != nullptr; }
	};

	struct Mount {
		uf::stl::string prefix = "";
		uf::stl::string path = "";
		int priority = 0;
		pod::PointeredUserdata userdata;

		bool   (*exists)    (pod::Mount&, const uf::stl::string&) = nullptr;
		size_t (*size)      (pod::Mount&, const uf::stl::string&) = nullptr;
		size_t (*mtime)     (pod::Mount&, const uf::stl::string&) = nullptr;
		bool   (*read)      (pod::Mount&, const uf::stl::string&, uf::stl::vector<uint8_t>&) = nullptr;
		size_t (*write)     (pod::Mount&, const uf::stl::string&, const void*, size_t) = nullptr;
		bool   (*mkdir)     (pod::Mount&, const uf::stl::string&) = nullptr;
		bool   (*remove)    (pod::Mount&, const uf::stl::string&) = nullptr;
		bool   (*stream)    (pod::Mount&, const uf::stl::string&, size_t, std::function<bool(const uint8_t* data, size_t size)>) = nullptr;
		pod::File (*open)   (pod::Mount&, const uf::stl::string&) = nullptr;

		uf::stl::vector<uf::stl::string> (*list)(pod::Mount&, const uf::stl::string&, const uf::stl::string&, bool) = nullptr;

		bool   (*readRange) (pod::Mount&, const uf::stl::string&, size_t, size_t, uf::stl::vector<uint8_t>&) = nullptr;
		bool   (*readRanges)(pod::Mount&, const uf::stl::string&, const uf::stl::vector<pod::Range>&, uf::stl::vector<uint8_t>&) = nullptr;
		// how a file is encoded when its name does not say ("json", "msgpack"; "": by its name)
		uf::stl::string (*format)(pod::Mount&, const uf::stl::string&) = nullptr;
	};

}

namespace uf {
	namespace vfs {
		extern UF_API uf::stl::vector<pod::Mount> mounts;
		struct UF_API Mount {
			size_t hash = {};
			const pod::Mount* ptr = NULL;
			bool temp = false;
			~Mount();
		};

		uf::vfs::Mount UF_API mount( const pod::Mount& mount, bool = false );
		bool UF_API unmount( size_t );
		bool UF_API unmount( const uf::vfs::Mount& );
		bool UF_API unmount( const uf::stl::string& prefix, const uf::stl::string& base );

		bool UF_API exists( const uf::stl::string& path );
		size_t UF_API size( const uf::stl::string& path );
		size_t UF_API mtime( const uf::stl::string& path );
		bool UF_API read( const uf::stl::string& path, uf::stl::vector<uint8_t>& buffer );
		
		size_t UF_API write( const uf::stl::string& path, const void* data, size_t len );
		size_t UF_API write( const uf::stl::string& path, uf::stl::vector<uint8_t>& buffer );
		bool UF_API mkdir( const uf::stl::string& path );
		bool UF_API remove( const uf::stl::string& path ); // a file taken off what has it (a pack's is read only: not)
		uf::stl::vector<uf::stl::string> UF_API list( const uf::stl::string& path, const uf::stl::string& extension = "", bool recursive = false );
		bool UF_API stream( const uf::stl::string& path, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size)> callback );
		pod::File UF_API open( const uf::stl::string& path );
		
		bool UF_API readRange( const uf::stl::string& path, size_t start, size_t len, uf::stl::vector<uint8_t>& buffer );
		bool UF_API readRanges( const uf::stl::string& path, const uf::stl::vector<pod::Range>& ranges, uf::stl::vector<uint8_t>& buffer );
		// its encoding, per the mount that has it (a pack's entry is by its table, whatever its name): "" by its name
		uf::stl::string UF_API format( const uf::stl::string& path );
		
		// a disk folder (the uri's path) read under `point` of the uri's prefix, as a pack mounts at a point: `scene://` + `dev/` reads dev/scene.json from it
		pod::Mount UF_API createDiskMount( const uf::stl::string& uri, int priority = 0, const uf::stl::string& point = "" );
		// where a path is on disk, and whether it is (by the mount that has it, or, when none does yet, the first of its prefix)
		uf::stl::string UF_API resolveBase( const uf::stl::string& path );
		bool UF_API isPhysical( const uf::stl::string& path );
		// the priority of the mount a path is read from (INT_MIN: none has it)
		int UF_API priorityOf( const uf::stl::string& path );

		// how data/ is laid out: each scheme and the folder under a root it reads (data:// the root itself)
		struct UF_API Scheme {
			uf::stl::string prefix, folder;
		};
		extern UF_API uf::stl::vector<Scheme> schemes;
		// a path as data/ lays it out (scene://dev/scene.json is scenes/dev/scene.json; "" when its scheme is not one of data/'s), and back
		uf::stl::string UF_API layoutOf( const uf::stl::string& path );
		uf::stl::string UF_API uriOf( const uf::stl::string& layout );
		// what reads a path inside a container file (`scene://dev/world.pack/graph.json` from world.pack), asked before the mounts: NULL when the path
		// is not inside one; set by what reads such files (uf::pack), the mount it gives kept for as long as the program runs
		extern UF_API pod::Mount* (*container)( const uf::stl::string& prefix, const uf::stl::string& relative );
		// a folder laid out as data/ is (an addon), mounted over what is below `priority`: each scheme at it, data:// 50 below
		uf::stl::vector<uf::vfs::Mount> UF_API mountRoot( const uf::stl::string& root, int priority, bool temp = false );

		struct Lock {
			Lock();
			~Lock();

			Lock(const Lock&) = delete;
			Lock& operator=(const Lock&) = delete;
		};
		void UF_API lock();
		void UF_API unlock();
	}
}

#include "macros.inl"