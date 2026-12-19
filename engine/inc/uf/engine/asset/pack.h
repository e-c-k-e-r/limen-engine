#pragma once

// a pack: one file of what a folder held (a model's graph and its buffers, a scene's prefabs, an addon), mounted in the VFS to be read as
// that folder; its header and table of contents come first, then the entries, each at a multiple of 32 bytes, in the order they were added
// an entry is a path (as the folder had it), a variant of it ("" the whole, "min", "dtex", ...), how it is stored and where
// a reader keeps the table only: entries are read from the file when asked, by range

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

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
		uint32_t targets = 0; // what its variants were kept for (0: all kept)
		uint32_t hash = 0; // of the table of contents
		uint8_t reserved[24] = {};
	};
	struct PackEntry {
		uint32_t path = 0, variant = 0; // offsets into the strings
		uint8_t format = 0, compression = 0;
		uint16_t flags = 0;
		uint32_t offset = 0; // in units of uf::pack::ALIGNMENT
		uint32_t stored = 0, size = 0; // in the file, read
		uint32_t hash = 0; // of what is read
		uint32_t reserved = 0;
	};
	static_assert( sizeof(PackHeader) == 64 && sizeof(PackEntry) == 32, "what a pack is in its file" );
}

namespace uf {
	namespace pack {
		constexpr size_t ALIGNMENT = 32;

		enum class Format : uint8_t { RAW, JSON, MSGPACK, NATIVE };
		enum class Compression : uint8_t { NONE, LZ4, ZLIB };
		namespace flags {
			constexpr uint16_t RANGED = 1 << 0; // read by parts: never compressed
			constexpr uint16_t PREFAB = 1 << 1; // loads as an entity
		}
		// what a pack's variants were kept for (its header's `targets`)
		namespace targets {
			constexpr uint32_t DREAMCAST = 1 << 0;
		}

		struct UF_API Entry {
			uf::stl::string path, variant;
			Format format = Format::RAW;
			Compression compression = Compression::NONE;
			uint16_t flags = 0;
			uint64_t offset = 0; // in bytes
			uint32_t stored = 0, size = 0, hash = 0;
		};

		// the variants a loose file names as `name.<variant>.ext` (meshes.min.bin is meshes.bin's "min")
		extern UF_API uf::stl::vector<uf::stl::string> variants;

		// what a loose file's name says of it: graph.msgpack.lz4 is graph.json, as msgpack, compressed with LZ4; meshes.min.bin is meshes.bin's "min"
		struct UF_API Name {
			uf::stl::string path, variant;
			Format format = Format::RAW;
			Compression compression = Compression::NONE;
		};
		Name UF_API nameOf( const uf::stl::string& loose );
		// and back: meshes.bin's "min" is meshes.min.bin
		uf::stl::string UF_API looseOf( const uf::stl::string& path, const uf::stl::string& variant );
		uf::stl::string UF_API formatName( Format ); // as the serializer calls it: "json", "msgpack", or "" (raw, our own)
		uint32_t UF_API hashOf( const void* data, size_t size );

		class UF_API Writer {
		public:
			uint32_t targets = 0;

			// what is read back (compressed here when asked); false: that path and variant are in it already, or it could not be compressed
			bool add( const uf::stl::string& path, const void* data, size_t size, Format = Format::RAW, Compression = Compression::NONE, const uf::stl::string& variant = "", uint16_t flags = 0 );
			bool add( const uf::stl::string& path, const uf::stl::vector<uint8_t>& bytes, Format format = Format::RAW, Compression compression = Compression::NONE, const uf::stl::string& variant = "", uint16_t flags = 0 ) {
				return add( path, bytes.data(), bytes.size(), format, compression, variant, flags );
			}
			// every file under a folder (a VFS path or one on disk), by its path inside it; what each is from its name (nameOf), compressed as it
			// was; of a file there as JSON and as msgpack, the msgpack; how many were added
			size_t addFolder( const uf::stl::string& folder );
			// as add, but over what that path and variant had
			bool put( const uf::stl::string& path, const void* data, size_t size, Format = Format::RAW, Compression = Compression::NONE, const uf::stl::string& variant = "", uint16_t flags = 0 );

			uf::stl::vector<uint8_t> write() const;
			bool write( const uf::stl::string& filename ) const;

			size_t size() const { return m_items.size(); }
		private:
			struct Item {
				Entry entry;
				uf::stl::vector<uint8_t> stored;
			};
			uf::stl::vector<Item> m_items;
			uf::stl::unordered_map<uf::stl::string, size_t> m_index;
		};

		class UF_API Reader {
		public:
			uf::stl::string why; // what open() refused

			// its header and table of contents, from a file (through the VFS), or all of it from memory (kept, or borrowed and kept by the caller)
			bool open( const uf::stl::string& filename );
			bool open( uf::stl::vector<uint8_t>&& pack );
			bool open( const uint8_t* data, size_t size );

			const pod::PackHeader& header() const { return m_header; }
			const uf::stl::vector<Entry>& entries() const { return m_entries; }
			const uf::stl::string& filename() const { return m_filename; }
			size_t mtime() const { return m_mtime; }

			// the entry at `path` of the first of `variants` it has; NULL: none
			const Entry* find( const uf::stl::string& path, const uf::stl::vector<uf::stl::string>& variants = { "" } ) const;
			bool directory( const uf::stl::string& path ) const; // something is under it
			// what an entry is, decompressed and checked against its hash
			bool read( const Entry&, uf::stl::vector<uint8_t>& out ) const;
			// a part of it (of a compressed one: read whole first)
			bool readRange( const Entry&, size_t start, size_t length, uf::stl::vector<uint8_t>& out ) const;
		private:
			bool fetch( uint64_t offset, size_t length, uf::stl::vector<uint8_t>& out ) const;
			bool parse( const uf::stl::vector<uint8_t>& head, const uf::stl::vector<uint8_t>& toc );

			pod::PackHeader m_header;
			uf::stl::vector<Entry> m_entries;
			uf::stl::unordered_map<uf::stl::string, size_t> m_index;
			uf::stl::unordered_set<uf::stl::string> m_directories;
			uf::stl::string m_filename;
			size_t m_mtime = 0;
			uf::stl::vector<uint8_t> m_owned;
			const uint8_t* m_memory = NULL;
			size_t m_memorySize = 0;
		};

		// what is under `root` inside a pack ("models/"), read as what is under `uri` ("mdl://"): by the names its folder had (meshes.min.bin is
		// meshes.bin's "min"); read only; one reader is shared by the mounts of its roots
		pod::Mount UF_API mount( const uf::stl::string& uri, const std::shared_ptr<Reader>& reader, const uf::stl::string& root = "", int priority = 150 );
		// what a pack holds as bytes that a folder holds as JSON (a description, a graph's: their modules say), each tried in turn: `at` is where the
		// file is as it is read (what is beside it is said from there)
		struct UF_API Converter {
			std::function<bool( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string& at, uf::stl::vector<uint8_t>& bytes )> pack;
			std::function<bool( const uf::stl::string& path, const uf::stl::vector<uint8_t>& bytes, const uf::stl::string& at, ext::json::Value& json )> unpack;
		};
		void UF_API registerConverter( const Converter& );
		// JSON (as a folder has it) as its bytes; false: it is a file of JSON (what a script reads), kept as it is
		bool UF_API packJson( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string& at, uf::stl::vector<uint8_t>& bytes );
		// a pack as the folder it was: each entry as a file of its name, what it holds as bytes as JSON; how many were written
		size_t UF_API unpack( const uf::stl::string& file, const uf::stl::string& folder );

		// a pack's file written again in place (through one beside it, then renamed, so one being read is never cut), and what reads it from then on
		// reads the new one: a writer's whole, or what a pack has with `files` (by their paths in it, as a folder names them: scenes/dev/scene.json) put over
		bool UF_API replace( const uf::stl::string& file, const Writer& writer );
		bool UF_API update( const uf::stl::string& file, const uf::stl::unordered_map<uf::stl::string, uf::stl::string>& files );
		struct Put { uf::stl::vector<uint8_t> bytes; Format format = Format::RAW; };
		bool UF_API update( const uf::stl::string& file, const uf::stl::unordered_map<uf::stl::string, Put>& entries ); // (each as its format says)
		// a pack laid out as data/ is, mounted as uf::vfs::mountRoot mounts a folder
		uf::stl::vector<uf::vfs::Mount> UF_API mountRoot( const std::shared_ptr<Reader>& reader, int priority, bool temp = false );
		// addons/ (beside data/): each folder and each pack there, laid out as data/ is, over it (by name, a later one over an earlier); once; what was mounted
		uf::stl::vector<uf::stl::string> UF_API mountAddons();

		// a pack read as a folder of its own name: `scene://dev/world.pack/graph.json` is world.pack's graph.json (opened the first time a path in it is
		// asked for, again when its file changes); its reader, NULL when it is not one
		std::shared_ptr<Reader> UF_API containerOf( const uf::stl::string& uri );
		// what loading a pack loads: its manifest's root, else its graph.json, else its first prefab, as a path in it; "": none
		uf::stl::string UF_API rootOf( const uf::stl::string& uri );

		// what a pack says of itself: its pack.json (bytes in a pack, JSON in a folder)
		struct UF_API Manifest {
			uf::stl::string name, kind; // kind: scene, model, material, prefab
			uf::stl::string root; // what loading it loads (its graph, prefab, material)
			uf::stl::string scene; // what loading it as a scene loads
			uf::stl::string icon;
			pod::Vector2f size = { 1, 1 }; // a material's repeat, metres
			uf::stl::vector<uf::stl::string> dtex; // a material's slots' Dreamcast formats: <slot>:<format>
			static const uf::property::Table& properties();
		};
		// a pack's, or a folder's; false: it has none
		bool UF_API manifestOf( const uf::stl::string& uri, Manifest& );
		uf::stl::vector<uint8_t> UF_API bytesOf( const Manifest& );
		uf::stl::string UF_API jsonOf( const Manifest& );

		// for a finished image (a release's disc), what a target never reads left out (the Dreamcast: an entry whose path it has a variant of, dtex,
		// or min where its graph does not want its meshes whole; a graph's image it has the dtex of; a file it reads another of beside it, X.png
		// beside X.dtex, X.ogg or X.wav beside X.adp): a pack written again without them (its header saying for what); how many were left out
		size_t UF_API strip( const uf::stl::string& file, uint32_t targets, uf::stl::string* why = NULL );
		// a folder laid out as data/ is (a disc's stage): its packs stripped, and the images and sounds loose in it the target reads another of (beside
		// them, or converted into the cache it has: what the PC's has is what is staged); what was left out, said
		uf::stl::string UF_API stripFolder( const uf::stl::string& folder, uint32_t targets );

		// what is written under a mount of it is kept in a pack's writer instead (an exporter that writes files writes a pack): *.bin are buffers read
		// by range (ranged), JSON and msgpack are compressed, the rest is kept as it is
		struct UF_API Collector {
			Writer writer;
			std::mutex mutex;
		};
		pod::Mount UF_API collect( const uf::stl::string& uri, const std::shared_ptr<Collector>& collector );
	}
}
