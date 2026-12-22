#pragma once

#include <limen/config.h>
#include <limen/utils/io/vfs.h>

namespace pod {
#pragma pack(push, 1)
	struct VpkData {
		uint32_t crc;
		uint16_t preloadBytes;
		uint16_t archiveIndex;
		uint32_t entryOffset;
		uint32_t entryLength;
		uint16_t terminator;
	};
#pragma pack(pop)

	struct VpkFile {
		VpkData metadata;
		uint32_t dirFileOffset;
		limen::stl::vector<uint8_t> preloadData;
	};

	struct VpkArchive {
		limen::stl::string basePath;
		limen::stl::unordered_map<limen::stl::string, VpkFile> files;
	};
};

namespace ext {
	namespace valve {
		bool LIMEN_API loadVpk( pod::VpkArchive& vpk, const limen::stl::string& filename );
		bool LIMEN_API readVpk( const pod::VpkArchive& vpk, const limen::stl::string& filename, limen::stl::vector<uint8_t>& buffer );
		bool LIMEN_API readVpkRange( const pod::VpkArchive& vpk, const limen::stl::string& path, size_t start, size_t len, limen::stl::vector<uint8_t>& buffer );

		limen::vfs::Mount LIMEN_API mountVpk( const limen::stl::string& uri, bool temp = false );
		limen::vfs::Mount LIMEN_API mountGame( const limen::stl::string& uri, bool temp = false );
		pod::Mount LIMEN_API createVpkMount( const limen::stl::string& uri, int priority = 0 ); // exposed here in the weird twisted event non-Steam VPK files are shipped
		limen::stl::vector<limen::stl::string> LIMEN_API steamLibraries(); // where Steam's games are (its steamapps/common folders)
	}
}