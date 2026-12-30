#pragma once

#include <limen/config.h>
#include <limen/utils/init/init.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/userdata/userdata.h>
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
		limen::stl::string prefix = "";
		limen::stl::string path = "";
		int priority = 0;
		pod::Userdata userdata;

		bool   (*exists)    (pod::Mount&, const limen::stl::string&) = nullptr;
		size_t (*size)      (pod::Mount&, const limen::stl::string&) = nullptr;
		size_t (*mtime)     (pod::Mount&, const limen::stl::string&) = nullptr;
		bool   (*read)      (pod::Mount&, const limen::stl::string&, limen::stl::vector<uint8_t>&) = nullptr;
		size_t (*write)     (pod::Mount&, const limen::stl::string&, const void*, size_t) = nullptr;
		bool   (*mkdir)     (pod::Mount&, const limen::stl::string&) = nullptr;
		bool   (*remove)    (pod::Mount&, const limen::stl::string&) = nullptr;
		bool   (*stream)    (pod::Mount&, const limen::stl::string&, size_t, std::function<bool(const uint8_t* data, size_t size)>) = nullptr;
		pod::File (*open)   (pod::Mount&, const limen::stl::string&) = nullptr;

		limen::stl::vector<limen::stl::string> (*list)(pod::Mount&, const limen::stl::string&, const limen::stl::string&, bool) = nullptr;

		bool   (*readRange) (pod::Mount&, const limen::stl::string&, size_t, size_t, limen::stl::vector<uint8_t>&) = nullptr;
		bool   (*readRanges)(pod::Mount&, const limen::stl::string&, const limen::stl::vector<pod::Range>&, limen::stl::vector<uint8_t>&) = nullptr;
		// how a file is encoded when its name does not say ("json", "msgpack"; "": by its name)
		limen::stl::string (*format)(pod::Mount&, const limen::stl::string&) = nullptr;
		uint64_t owner = 0; // what mounted it: limen::init::current() as it was (an addon's library or its service), 0 the engine
		uint64_t sequence = 0; // when it was mounted: of mounts of one priority, the one mounted first is read first, whatever priorities change since
	};

}

namespace limen {
	namespace vfs {
		extern LIMEN_API limen::stl::vector<pod::Mount> mounts;
		struct LIMEN_API Mount {
			size_t hash = {};
			const pod::Mount* ptr = NULL;
			bool temp = false;
			~Mount();
		};

		limen::vfs::Mount LIMEN_API mount( const pod::Mount& mount, bool = false );
		bool LIMEN_API unmount( size_t );
		bool LIMEN_API unmount( const limen::vfs::Mount& );
		bool LIMEN_API unmount( const limen::stl::string& prefix, const limen::stl::string& base );
		// takes out the mounts read by code `in` holds (a closing module's): how many
		size_t LIMEN_API forget( const std::function<bool( const void* )>& in );

		bool LIMEN_API exists( const limen::stl::string& path );
		size_t LIMEN_API size( const limen::stl::string& path );
		size_t LIMEN_API mtime( const limen::stl::string& path );
		bool LIMEN_API read( const limen::stl::string& path, limen::stl::vector<uint8_t>& buffer );
		
		size_t LIMEN_API write( const limen::stl::string& path, const void* data, size_t len );
		size_t LIMEN_API write( const limen::stl::string& path, limen::stl::vector<uint8_t>& buffer );
		bool LIMEN_API mkdir( const limen::stl::string& path );
		bool LIMEN_API remove( const limen::stl::string& path ); // a file taken off what has it (a pack's is read only: not)
		limen::stl::vector<limen::stl::string> LIMEN_API list( const limen::stl::string& path, const limen::stl::string& extension = "", bool recursive = false );
		bool LIMEN_API stream( const limen::stl::string& path, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size)> callback );
		pod::File LIMEN_API open( const limen::stl::string& path );
		
		bool LIMEN_API readRange( const limen::stl::string& path, size_t start, size_t len, limen::stl::vector<uint8_t>& buffer );
		bool LIMEN_API readRanges( const limen::stl::string& path, const limen::stl::vector<pod::Range>& ranges, limen::stl::vector<uint8_t>& buffer );
		// its encoding, per the mount that has it (a pack's entry is by its table, whatever its name): "" by its name
		limen::stl::string LIMEN_API format( const limen::stl::string& path );
		
		// a disk folder (the uri's path) read under `point` of the uri's prefix, as a pack mounts at a point: `scene://` + `dev/` reads dev/scene.json from it
		pod::Mount LIMEN_API createDiskMount( const limen::stl::string& uri, int priority = 0, const limen::stl::string& point = "" );
		// where a path is on disk, and whether it is (by the mount that has it, or, when none does yet, the first of its prefix)
		limen::stl::string LIMEN_API resolveBase( const limen::stl::string& path );
		bool LIMEN_API isPhysical( const limen::stl::string& path );
		// what mounted where a path is read from (pod::Mount::owner), 0 the engine's or none
		uint64_t LIMEN_API ownerOf( const limen::stl::string& path );
		// the priority of the mount a path is read from (INT_MIN: none has it)
		int LIMEN_API priorityOf( const limen::stl::string& path );
		// the mount a path is read from (its handle's hash; 0: none has it)
		size_t LIMEN_API mountOf( const limen::stl::string& path );
		// a mount read before or after others from now on (a higher priority first); false if it isn't mounted
		bool LIMEN_API setPriority( const limen::vfs::Mount&, int priority );

		// how data/ is laid out: each scheme and the folder under a root it reads (data:// the root itself)
		struct LIMEN_API Scheme {
			limen::stl::string prefix, folder;
		};
		extern LIMEN_API limen::stl::vector<Scheme> schemes;
		// a path as data/ lays it out (scene://dev/scene.json is scenes/dev/scene.json; "" when its scheme is not one of data/'s), and back
		limen::stl::string LIMEN_API layoutOf( const limen::stl::string& path );
		limen::stl::string LIMEN_API uriOf( const limen::stl::string& layout );
		// what reads a path inside a container file (`scene://dev/world.pack/graph.json` from world.pack), asked before the mounts: NULL when the path
		// is not inside one; set by what reads such files (limen::pack), the mount it gives kept for as long as the program runs
		extern LIMEN_API pod::Mount* (*container)( const limen::stl::string& prefix, const limen::stl::string& relative );
		// a folder laid out as data/ is (an addon), mounted over what is below `priority`: each scheme at it, data:// 50 below
		// `overlay`: read only, over what is shipped (an addon's folder): it answers for the files it has, never takes a write, and a folder is the base's
		limen::stl::vector<limen::vfs::Mount> LIMEN_API mountRoot( const limen::stl::string& root, int priority, bool temp = false, bool overlay = false );

		struct LIMEN_API Lock {
			Lock();
			~Lock();

			Lock(const Lock&) = delete;
			Lock& operator=(const Lock&) = delete;
		};
		void LIMEN_API lock();
		void LIMEN_API unlock();
	}
}

#include "macros.inl"