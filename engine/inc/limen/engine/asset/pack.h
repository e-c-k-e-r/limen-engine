#pragma once

// a pack: one file of what a folder held (a model's graph and its buffers, a scene's prefabs, an addon), mounted in the VFS to be read as
// that folder; its header and table of contents come first, then the entries, each at a multiple of 32 bytes, in the order they were added
// an entry is a path (as the folder had it), a variant of it ("" the whole, "min", "dtex", ...), how it is stored and where
// a reader keeps the table only: entries are read from the file when asked, by range

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <functional>

namespace pod {
	// little-endian, as it is in the file
	struct PackHeader {
		char magic[4] = { 'U', 'F', 'P', 'K' };
		uint16_t version = 1;
		uint16_t flags = 0;
		uint32_t entries = 0;
		uint32_t toc = 0, tocSize = 0; // the entries, then the strings
		uint32_t strings = 0, stringsSize = 0;
		uint32_t manifest = ~0u; // the entry that is pack.json
		uint32_t targets = 0; // targets its variants were stripped for, 0: none stripped
		uint32_t hash = 0; // of the table of contents
		uint8_t reserved[24] = {};
	};
	struct PackEntry {
		uint32_t path = 0, variant = 0; // offsets into the strings
		uint8_t format = 0, compression = 0;
		uint16_t flags = 0;
		uint32_t offset = 0; // in units of limen::pack::ALIGNMENT
		uint32_t stored = 0, size = 0; // in the file, read
		uint32_t hash = 0; // of what is read
		uint32_t reserved = 0;
	};
	static_assert( sizeof(PackHeader) == 64 && sizeof(PackEntry) == 32, "what a pack is in its file" );
}

namespace limen {
	namespace pack {
		constexpr size_t ALIGNMENT = 32;

		enum class Format : uint8_t { RAW, JSON, MSGPACK, NATIVE };
		enum class Compression : uint8_t { NONE, LZ4, ZLIB };
		namespace flags {
			constexpr uint16_t RANGED = 1 << 0; // read by parts: never compressed
			constexpr uint16_t PREFAB = 1 << 1; // loads as an entity
		}
		// the header's `targets` bits
		namespace targets {
			constexpr uint32_t DREAMCAST = 1 << 0;
		}

		struct LIMEN_API Entry {
			limen::stl::string path, variant;
			Format format = Format::RAW;
			Compression compression = Compression::NONE;
			uint16_t flags = 0;
			uint64_t offset = 0; // in bytes
			uint32_t stored = 0, size = 0, hash = 0;
		};

		// variants a loose file names as `name.<variant>.ext`: meshes.min.bin is meshes.bin's "min"
		extern LIMEN_API limen::stl::vector<limen::stl::string> variants;

		// a loose file's name parsed: graph.msgpack.lz4 is graph.json as msgpack compressed with LZ4; meshes.min.bin is meshes.bin's "min"
		struct LIMEN_API Name {
			limen::stl::string path, variant;
			Format format = Format::RAW;
			Compression compression = Compression::NONE;
		};
		Name LIMEN_API nameOf( const limen::stl::string& loose );
		// and back: meshes.bin's "min" is meshes.min.bin
		limen::stl::string LIMEN_API looseOf( const limen::stl::string& path, const limen::stl::string& variant );
		limen::stl::string LIMEN_API formatName( Format ); // the serializer's name: "json", "msgpack", "" for raw
		uint32_t LIMEN_API hashOf( const void* data, size_t size );

		class LIMEN_API Writer {
		public:
			uint32_t targets = 0;

			// compressed here when asked; false: the path and variant exist already, or compression failed
			bool add( const limen::stl::string& path, const void* data, size_t size, Format = Format::RAW, Compression = Compression::NONE, const limen::stl::string& variant = "", uint16_t flags = 0 );
			bool add( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes, Format format = Format::RAW, Compression compression = Compression::NONE, const limen::stl::string& variant = "", uint16_t flags = 0 ) {
				return add( path, bytes.data(), bytes.size(), format, compression, variant, flags );
			}
			// every file under a VFS or disk folder by relative path, typed by nameOf, compression kept; msgpack wins over JSON; how many
			size_t addFolder( const limen::stl::string& folder );
			// add, replacing that path and variant
			bool put( const limen::stl::string& path, const void* data, size_t size, Format = Format::RAW, Compression = Compression::NONE, const limen::stl::string& variant = "", uint16_t flags = 0 );

			limen::stl::vector<uint8_t> write() const;
			bool write( const limen::stl::string& filename ) const;

			size_t size() const { return m_items.size(); }
		private:
			struct Item {
				Entry entry;
				limen::stl::vector<uint8_t> stored;
			};
			limen::stl::vector<Item> m_items;
			limen::stl::unordered_map<limen::stl::string, size_t> m_index;
		};

		class LIMEN_API Reader {
		public:
			limen::stl::string why; // why open() refused

			// header and table of contents from a VFS file, or the whole pack from memory, owned or borrowed for the caller to keep alive
			bool open( const limen::stl::string& filename );
			bool open( limen::stl::vector<uint8_t>&& pack );
			bool open( const uint8_t* data, size_t size );

			const pod::PackHeader& header() const { return m_header; }
			const limen::stl::vector<Entry>& entries() const { return m_entries; }
			const limen::stl::string& filename() const { return m_filename; }
			size_t mtime() const { return m_mtime; }

			// the entry at `path` of the first of `variants` it has; NULL: none
			const Entry* find( const limen::stl::string& path, const limen::stl::vector<limen::stl::string>& variants = { "" } ) const;
			bool directory( const limen::stl::string& path ) const; // something is under it
			// an entry decompressed and checked against its hash
			bool read( const Entry&, limen::stl::vector<uint8_t>& out ) const;
			// a byte range; a compressed entry is read whole first
			bool readRange( const Entry&, size_t start, size_t length, limen::stl::vector<uint8_t>& out ) const;
		private:
			bool fetch( uint64_t offset, size_t length, limen::stl::vector<uint8_t>& out ) const;
			bool parse( const limen::stl::vector<uint8_t>& head, const limen::stl::vector<uint8_t>& toc );

			pod::PackHeader m_header;
			limen::stl::vector<Entry> m_entries;
			limen::stl::unordered_map<limen::stl::string, size_t> m_index;
			limen::stl::unordered_set<limen::stl::string> m_directories;
			limen::stl::string m_filename;
			size_t m_mtime = 0;
			limen::stl::vector<uint8_t> m_owned;
			const uint8_t* m_memory = NULL;
			size_t m_memorySize = 0;
		};

		// mounts `root` inside a pack, "models/", read only at `uri`, "mdl://", under its loose names; mounts share one reader
		pod::Mount LIMEN_API mount( const limen::stl::string& uri, const std::shared_ptr<Reader>& reader, const limen::stl::string& root = "", int priority = 150 );
		// converts JSON a folder holds, a description or a graph's, to the bytes a pack holds and back; tried in turn
		// `at` is the file's read path, which sibling paths resolve against
		struct LIMEN_API Converter {
			std::function<bool( const limen::stl::string& path, const ext::json::Value& json, const limen::stl::string& at, limen::stl::vector<uint8_t>& bytes )> pack;
			std::function<bool( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes, const limen::stl::string& at, ext::json::Value& json )> unpack;
		};
		size_t LIMEN_API registerConverter( const Converter& ); // its id
		bool LIMEN_API unregisterConverter( size_t id );
		// a folder's JSON as pack bytes; false: plain JSON a script reads, kept as is
		bool LIMEN_API encodeJson( const limen::stl::string& path, const ext::json::Value& json, const limen::stl::string& at, limen::stl::vector<uint8_t>& bytes );
		// writes a pack back out as a folder, entries as files, packed bytes as JSON; how many were written
		size_t LIMEN_API unpack( const limen::stl::string& file, const limen::stl::string& folder );

		// rewrites a pack in place via a sibling file and a rename so readers never see it cut, and repoints its readers:
		// a writer's whole pack, or the pack with `files` replaced by their paths in it, e.g. scenes/dev/scene.json
		bool LIMEN_API replace( const limen::stl::string& file, const Writer& writer );
		bool LIMEN_API update( const limen::stl::string& file, const limen::stl::unordered_map<limen::stl::string, limen::stl::string>& files );
		struct Put { limen::stl::vector<uint8_t> bytes; Format format = Format::RAW; };
		bool LIMEN_API update( const limen::stl::string& file, const limen::stl::unordered_map<limen::stl::string, Put>& entries ); // each in its own format
		// a pack laid out as data/, mounted as limen::vfs::mountRoot mounts a folder
		limen::stl::vector<limen::vfs::Mount> LIMEN_API mountRoot( const std::shared_ptr<Reader>& reader, int priority, bool temp = false );
		// each folder and pack in addons/ beside data/, laid out as data/ and over it, later names over earlier, a folder's common pack with it;
		// once; what was mounted
		limen::stl::vector<limen::stl::string> LIMEN_API mountAddons();
		// an add-on's common pack: what its game's files are as the engine reads them (models, pictures, sounds, descriptions), laid out as data/,
		// that the scenes exported with exporter.addons `common` read; where neither the add-on's library nor the game is (the Dreamcast)
		limen::stl::string LIMEN_API commonOf( const limen::stl::string& addon ); // addons://<addon>/common.pack
		// mounted over data/ as its folder is, as the engine starts and as an export first writes it; false: there is none
		bool LIMEN_API mountCommon( const limen::stl::string& addon );
		bool LIMEN_API unmountCommon( const limen::stl::string& addon );
		bool LIMEN_API commonMounted( const limen::stl::string& addon );

		// a pack read as a folder of its name: `scene://dev/world.pack/graph.json` is world.pack's graph.json, opened on first use and again when
		// the file changes; its reader, NULL if the uri is not in a pack
		std::shared_ptr<Reader> LIMEN_API containerOf( const limen::stl::string& uri );
		// the path a pack loads: its manifest's root, else graph.json, else its first prefab; "" if none
		limen::stl::string LIMEN_API rootOf( const limen::stl::string& uri );

		// pack.json: bytes in a pack, JSON in a folder
		struct LIMEN_API Manifest {
			limen::stl::string name;
			limen::stl::string root; // what loading it loads: its graph, prefab or material
			limen::stl::string scene; // what loading it as a scene loads; a save's: the scene's name, limen::save
			limen::stl::string map; // a save's: that scene's map
			limen::stl::string icon;
			uint64_t time = 0; // a save's: when, seconds since 1970
			pod::Vector2f size = { 1, 1 }; // a material's repeat, metres
			limen::stl::vector<limen::stl::string> dtex; // a material's slots' Dreamcast formats: <slot>:<format>
			limen::stl::vector<limen::stl::string> addons; // the add-ons it is read through (their readers, what they serve): loading it needs them on
			limen::stl::vector<limen::stl::string> commons; // the add-ons whose common packs it reads (limen::pack::commonOf): loading it needs them there
			static const limen::property::Table& properties();
		};
		// a pack's, or a folder's; false: it has none
		bool LIMEN_API manifestOf( const limen::stl::string& uri, Manifest& );
		// where a scene exports (the owner's rule): its map's export, limen::asset::exportOf, when the map is its own (in the scene's `folder`, or from a
		// mounted game: a map is its scene); else, another scene's map or none, scene://<name>.pack, unpacked scene://<name>/graph.json; read from a
		// pack (`from`), back to it. "" for a scene that needs its name and has none
		limen::stl::string LIMEN_API ofScene( const limen::stl::string& name, const limen::stl::string& folder, const limen::stl::string& map, bool packed = true, const limen::stl::string& from = "" );
		limen::stl::vector<uint8_t> LIMEN_API bytesOf( const Manifest& );
		limen::stl::string LIMEN_API jsonOf( const Manifest& );

		// for a release image such as a disc, rewrites a pack without what the target never reads, its header marking the target; how many dropped
		// for the Dreamcast: entries it has a dtex or min variant of, unless its graph wants whole meshes, images it has a dtex of, and files
		// shadowed by a sibling it reads instead: X.png beside X.dtex, X.ogg or X.wav beside X.adp
		size_t LIMEN_API strip( const limen::stl::string& file, uint32_t targets, limen::stl::string* why = NULL );
		// a data/ folder staged for a disc: packs stripped, loose images and sounds dropped where the target reads a sibling or a cached
		// conversion, the pc's cache being what is staged; a report of what was dropped
		limen::stl::string LIMEN_API stripFolder( const limen::stl::string& folder, uint32_t targets );

		// writes under its mount go to a pack writer instead, so an exporter that writes files writes a pack: *.bin are ranged buffers,
		// JSON and msgpack are compressed, the rest stored as is
		struct LIMEN_API Collector {
			Writer writer;
			std::mutex mutex;
		};
		pod::Mount LIMEN_API collect( const limen::stl::string& uri, const std::shared_ptr<Collector>& collector );
	}
}
