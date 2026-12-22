#include <uf/engine/asset/pack.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/graph/manifest.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/console.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/serialize/serializer.h>
#if UF_USE_LZ4
	#include <uf/ext/lz4/lz4.h>
#endif
#if UF_USE_ZLIB
	#include <uf/ext/zlib/zlib.h>
#endif

#include <algorithm>
#include <cstring>
#include <mutex>
#include <sstream>
#if !UF_ENV_DREAMCAST
	#include <filesystem>
#endif

uf::stl::vector<uf::stl::string> uf::pack::variants = { "min", "strip", "dtex" };

namespace {
	// a pack.json's bytes: MAGIC, VERSION (others refused), its properties
	constexpr uint32_t MANIFEST_MAGIC = 0x4D504655; // "UFPM"
	constexpr uint16_t MANIFEST_VERSION = 1;
	bool manifestFrom( const uf::stl::vector<uint8_t>& bytes, uf::pack::Manifest& manifest ) {
		uf::stl::reader r( bytes.data(), bytes.size() );
		if ( bytes.size() < 8 || r.u32() != MANIFEST_MAGIC || r.u16() != MANIFEST_VERSION ) return false;
		r.u16();
		return uf::property::unpackAll( uf::pack::Manifest::properties(), &manifest, r );
	}

	inline uint64_t aligned( uint64_t offset ) { return ( offset + uf::pack::ALIGNMENT - 1 ) / uf::pack::ALIGNMENT * uf::pack::ALIGNMENT; }
	inline uf::stl::string keyOf( const uf::stl::string& path, const uf::stl::string& variant ) { return path + '\n' + variant; }

	// a name's directory (with its slash) and the rest
	void split( const uf::stl::string& loose, uf::stl::string& directory, uf::stl::string& file ) {
		const size_t slash = loose.find_last_of( '/' );
		directory = slash == uf::stl::string::npos ? "" : loose.substr( 0, slash + 1 );
		file = slash == uf::stl::string::npos ? loose : loose.substr( slash + 1 );
	}
	uf::stl::string extensionOf( const uf::stl::string& file ) {
		const size_t dot = file.find_last_of( '.' );
		return dot == uf::stl::string::npos || dot == 0 ? "" : file.substr( dot + 1 );
	}
	uf::stl::string withoutExtension( const uf::stl::string& file ) {
		const size_t dot = file.find_last_of( '.' );
		return dot == uf::stl::string::npos || dot == 0 ? file : file.substr( 0, dot );
	}
	const char* nameOf( uf::pack::Format format ) {
		switch ( format ) {
			case uf::pack::Format::JSON: return "json";
			case uf::pack::Format::MSGPACK: return "msgpack";
			case uf::pack::Format::NATIVE: return "native";
			default: return "raw";
		}
	}
	const char* nameOf( uf::pack::Compression compression ) {
		switch ( compression ) {
			case uf::pack::Compression::LZ4: return "lz4";
			case uf::pack::Compression::ZLIB: return "zlib";
			default: return "none";
		}
	}
}

uf::pack::Name uf::pack::nameOf( const uf::stl::string& loose ) {
	Name name;
	uf::stl::string directory, file;
	::split( loose, directory, file );

	// a compression's extension is taken off metadata's (graph.msgpack.lz4); bvhs.lz4 is a file of that name, read as it is
	uf::stl::string extension = ::extensionOf( file );
	const uf::stl::string inner = ::extensionOf( ::withoutExtension( file ) );
	if ( inner == "json" || inner == "msgpack" ) {
		if ( extension == "lz4" ) { name.compression = Compression::LZ4; file = ::withoutExtension( file ); }
		else if ( extension == "gz" ) { name.compression = Compression::ZLIB; file = ::withoutExtension( file ); }
	}

	extension = ::extensionOf( file );
	if ( extension == "json" ) name.format = Format::JSON;
	else if ( extension == "msgpack" ) { name.format = Format::MSGPACK; file = ::withoutExtension( file ) + ".json"; extension = "json"; }
	else if ( extension == "native" ) { name.format = Format::NATIVE; file = ::withoutExtension( file ) + ".json"; extension = "json"; } // a description's bytes: graph.native is graph.json

	// a variant is a known word before the extension: lightmap.0.png is no one's variant
	const uf::stl::string stem = ::withoutExtension( file );
	const uf::stl::string variant = ::extensionOf( stem );
	if ( !variant.empty() && std::find( variants.begin(), variants.end(), variant ) != variants.end() ) {
		name.variant = variant;
		file = ::withoutExtension( stem ) + ( extension.empty() ? "" : "." + extension );
	}
	name.path = directory + file;
	return name;
}

uf::stl::string uf::pack::looseOf( const uf::stl::string& path, const uf::stl::string& variant ) {
	if ( variant.empty() ) return path;
	uf::stl::string directory, file;
	::split( path, directory, file );
	const uf::stl::string extension = ::extensionOf( file );
	if ( extension.empty() ) return path + "." + variant;
	return directory + ::withoutExtension( file ) + "." + variant + "." + extension;
}

uf::stl::string uf::pack::formatName( Format format ) {
	switch ( format ) {
		case Format::JSON: return "json";
		case Format::MSGPACK: return "msgpack";
		case Format::NATIVE: return "native";
		default: return "";
	}
}

uint32_t uf::pack::hashOf( const void* data, size_t size ) {
	return uf::algo::fnv1a_impl<uint32_t>::hash( uf::stl::string_view( (const char*) data, size ) );
}

// writer

bool uf::pack::Writer::put( const uf::stl::string& path, const void* data, size_t size, Format format, Compression compression, const uf::stl::string& variant, uint16_t flags ) {
	auto it = m_index.find( ::keyOf( path, variant ) );
	if ( it == m_index.end() ) return add( path, data, size, format, compression, variant, flags );
	// built as add builds it, then swapped into place
	Writer one;
	if ( !one.add( path, data, size, format, compression, variant, flags ) ) return false;
	m_items[it->second] = std::move( one.m_items.front() );
	return true;
}

bool uf::pack::Writer::add( const uf::stl::string& path, const void* data, size_t size, Format format, Compression compression, const uf::stl::string& variant, uint16_t flags ) {
	const auto key = ::keyOf( path, variant );
	if ( m_index.count( key ) > 0 ) return false;

	Item item;
	item.entry.path = path;
	item.entry.variant = variant;
	item.entry.format = format;
	item.entry.flags = flags;
	item.entry.size = (uint32_t) size;
	item.entry.hash = hashOf( data, size );

	// ranged entries are stored as is; others compressed only when smaller, only LZ4 is written
	if ( flags & flags::RANGED ) compression = Compression::NONE;
#if UF_USE_LZ4
	if ( compression == Compression::LZ4 && ext::lz4::compressToMemory( item.stored, data, size ) && item.stored.size() < size ) {
		item.entry.compression = Compression::LZ4;
	} else
#endif
	{
		item.entry.compression = Compression::NONE;
		item.stored.assign( (const uint8_t*) data, (const uint8_t*) data + size );
	}
	item.entry.stored = (uint32_t) item.stored.size();

	m_index[key] = m_items.size();
	m_items.emplace_back( std::move( item ) );
	return true;
}

size_t uf::pack::Writer::addFolder( const uf::stl::string& folder ) {
	uf::stl::string prefix, relative;
	uf::io::splitUri( folder, prefix, relative );
	if ( !relative.empty() && relative.back() != '/' ) relative += '/';
	const uf::stl::string base = folder.back() == '/' ? folder : folder + "/";

	// files by their pack key; of JSON and msgpack twins, the msgpack unless the JSON is newer
	struct Found { uf::stl::string file; Name name; size_t mtime = 0; };
	uf::stl::unordered_map<uf::stl::string, Found> found;
	for ( const auto& listed : uf::vfs::list( folder, "", true ) ) {
		if ( listed.compare( 0, relative.size(), relative ) != 0 ) continue; // another mount's, under another base
		Found candidate;
		candidate.file = base + listed.substr( relative.size() );
		candidate.name = nameOf( listed.substr( relative.size() ) );
		candidate.mtime = uf::io::mtime( candidate.file );
		auto key = ::keyOf( candidate.name.path, candidate.name.variant );
		auto it = found.find( key );
		if ( it == found.end() ) { found[key] = candidate; continue; }
		auto& chosen = it->second;
		if ( chosen.file == candidate.file ) continue;
		const bool binary = candidate.name.format == Format::MSGPACK && chosen.name.format == Format::JSON && candidate.mtime >= chosen.mtime;
		const bool newer = candidate.name.format == Format::JSON && chosen.name.format == Format::MSGPACK && candidate.mtime > chosen.mtime;
		if ( binary || newer ) chosen = candidate;
	}

	uf::stl::vector<uf::stl::string> keys;
	for ( auto& [ key, _ ] : found ) keys.emplace_back( key );
	std::sort( keys.begin(), keys.end() );

	size_t added = 0;
	for ( auto& key : keys ) {
		auto& f = found[key];
		uf::stl::vector<uint8_t> bytes;
		// decompressed by its name when the pack recompresses it; raw files like bvhs.lz4 stay as they are
		const bool read = f.name.compression != Compression::NONE ? uf::io::readAsBuffer( bytes, f.file ) : uf::vfs::read( f.file, bytes );
		if ( !read ) continue;
		// description or graph JSON is stored as bytes
		if ( f.name.format == Format::JSON || f.name.format == Format::MSGPACK ) {
			ext::json::Value json;
			ext::json::DecodingSettings settings;
			settings.encoding = f.name.format == Format::MSGPACK ? "msgpack" : "json";
			ext::json::decode( json, bytes, settings );
			uf::stl::vector<uint8_t> native;
			if ( uf::pack::encodeJson( f.name.path, json, base + f.name.path, native ) ) { if ( add( f.name.path, native, Format::NATIVE, Compression::NONE, f.name.variant ) ) ++added; continue; }
		}
		if ( add( f.name.path, bytes, f.name.format, f.name.compression, f.name.variant ) ) ++added;
	}
	return added;
}

namespace {
	uf::stl::vector<uf::pack::Converter>& converters() { static uf::stl::vector<uf::pack::Converter> list; return list; }
}
void uf::pack::registerConverter( const Converter& converter ) { ::converters().emplace_back( converter ); }
bool uf::pack::encodeJson( const uf::stl::string& path, const ext::json::Value& json, const uf::stl::string& at, uf::stl::vector<uint8_t>& bytes ) {
	if ( !ext::json::isObject( json ) ) return false;
	if ( path == "pack.json" ) { Manifest manifest; uf::property::load( Manifest::properties(), &manifest, json ); bytes = bytesOf( manifest ); return true; }
	for ( const auto& converter : ::converters() ) if ( converter.pack && converter.pack( path, json, at, bytes ) ) return true;
	return false;
}
size_t uf::pack::unpack( const uf::stl::string& file, const uf::stl::string& folder ) {
	Reader reader;
	if ( !reader.open( file ) ) { UF_MSG_ERROR( "{}: {}", file, reader.why ); return 0; }
	const uf::stl::string base = folder.empty() || folder.back() == '/' ? folder : folder + "/";
	size_t written = 0;
	for ( const auto& entry : reader.entries() ) {
		uf::stl::vector<uint8_t> bytes;
		if ( !reader.read( entry, bytes ) ) { UF_MSG_ERROR( "{}: {} could not be read", file, entry.path ); continue; }
		const auto loose = looseOf( entry.path, entry.variant );
		ext::json::Value json;
		bool asJson = false;
		if ( entry.format == Format::NATIVE ) {
			if ( entry.path == "pack.json" ) {
				Manifest manifest;
				if ( ::manifestFrom( bytes, manifest ) ) uf::property::save( Manifest::properties(), &manifest, json ), asJson = true;
			} else for ( const auto& converter : ::converters() ) if ( converter.unpack && converter.unpack( entry.path, bytes, file + "/" + entry.path, json ) ) { asJson = true; break; } // read in place: its relative names resolve there
			if ( !asJson ) { UF_MSG_ERROR( "{}: {} is bytes nothing reads as JSON", file, entry.path ); continue; }
		} else if ( entry.format == Format::MSGPACK ) {
			ext::json::DecodingSettings settings;
			settings.encoding = "msgpack";
			ext::json::decode( json, bytes, settings );
			asJson = true;
		}
		if ( asJson ) {
			const auto text = ext::json::encode( json, ext::json::EncodingSettings{ .pretty = true } );
			if ( uf::io::write( base + loose, text.data(), text.size() ) == text.size() ) ++written;
		} else if ( uf::io::write( base + loose, bytes.data(), bytes.size() ) == bytes.size() ) ++written;
	}
	return written;
}

uf::stl::vector<uint8_t> uf::pack::Writer::write() const {
	// the strings: "" first, each once
	uf::stl::string strings( 1, '\0' );
	uf::stl::unordered_map<uf::stl::string, uint32_t> ids = { { "", 0 } };
	auto idOf = [&]( const uf::stl::string& s ) -> uint32_t {
		auto it = ids.find( s );
		if ( it != ids.end() ) return it->second;
		const uint32_t id = (uint32_t) strings.size();
		strings.append( s ).push_back( '\0' );
		ids[s] = id;
		return id;
	};

	pod::PackHeader header;
	header.entries = (uint32_t) m_items.size();
	header.targets = targets;
	header.toc = sizeof(pod::PackHeader);

	uf::stl::vector<pod::PackEntry> entries( m_items.size() );
	for ( size_t i = 0; i < m_items.size(); ++i ) {
		const auto& e = m_items[i].entry;
		auto& out = entries[i];
		out.path = idOf( e.path );
		out.variant = idOf( e.variant );
		out.format = (uint8_t) e.format;
		out.compression = (uint8_t) e.compression;
		out.flags = e.flags;
		out.stored = e.stored;
		out.size = e.size;
		out.hash = e.hash;
		if ( e.path == "pack.json" && e.variant.empty() ) header.manifest = (uint32_t) i;
	}
	header.strings = header.toc + (uint32_t) ( entries.size() * sizeof(pod::PackEntry) );
	header.stringsSize = (uint32_t) strings.size();
	header.tocSize = header.strings + header.stringsSize - header.toc;

	// where each entry goes, in the order they were added; the same bytes stored once
	uint64_t cursor = ::aligned( header.toc + header.tocSize );
	uf::stl::unordered_map<uint64_t, uf::stl::vector<size_t>> same; // hash and stored size -> entries placed with them
	uf::stl::vector<bool> placed( m_items.size(), false );
	for ( size_t i = 0; i < m_items.size(); ++i ) {
		const auto& item = m_items[i];
		const uint64_t key = ( (uint64_t) item.entry.hash << 32 ) ^ item.entry.stored ^ ( (uint64_t) item.entry.compression << 24 );
		bool shared = false;
		for ( auto j : same[key] ) {
			if ( m_items[j].stored == item.stored ) { entries[i].offset = entries[j].offset; shared = true; break; }
		}
		if ( shared ) continue;
		entries[i].offset = (uint32_t) ( cursor / ALIGNMENT );
		placed[i] = true;
		same[key].emplace_back( i );
		cursor = ::aligned( cursor + item.stored.size() );
	}

	uf::stl::writer writer;
	writer.write( header ); // the hash is patched below
	writer.write( entries.data(), entries.size() );
	writer.bytes( strings.data(), strings.size() );
	{
		const auto& data = writer.data();
		header.hash = hashOf( data.data() + header.toc, header.tocSize );
		writer.seek( 0 );
		writer.write( header );
	}
	for ( size_t i = 0; i < m_items.size(); ++i ) {
		if ( !placed[i] ) continue;
		writer.seek( (uint32_t) ( (uint64_t) entries[i].offset * ALIGNMENT ) );
		writer.bytes( m_items[i].stored.data(), m_items[i].stored.size() );
	}
	return writer.data();
}

bool uf::pack::Writer::write( const uf::stl::string& filename ) const {
	// a disk file goes through replace() so its readers are repointed, even when written within the second it was read
	if ( uf::vfs::isPhysical( filename ) ) return uf::pack::replace( filename, *this );
	const auto bytes = write();
	return uf::io::write( filename, bytes.data(), bytes.size() ) == bytes.size();
}

// reader

bool uf::pack::Reader::open( const uf::stl::string& filename ) {
	m_filename = filename;
	m_memory = NULL; m_memorySize = 0; m_owned.clear();
	uf::stl::vector<uint8_t> head, toc;
	if ( !uf::vfs::readRange( filename, 0, sizeof(pod::PackHeader), head ) || head.size() != sizeof(pod::PackHeader) ) { why = "it cannot be read"; return false; }
	pod::PackHeader header;
	std::memcpy( &header, head.data(), sizeof(header) );
	if ( std::memcmp( header.magic, "UFPK", 4 ) != 0 ) { why = "it is not a pack"; return false; }
	if ( header.tocSize > 0 && ( !uf::vfs::readRange( filename, header.toc, header.tocSize, toc ) || toc.size() != header.tocSize ) ) { why = "its table of contents is cut"; return false; }
	m_mtime = uf::vfs::mtime( filename );
	m_memorySize = uf::vfs::size( filename );
	if ( !parse( head, toc ) ) return false;
	m_memorySize = 0;
	return true;
}

bool uf::pack::Reader::open( uf::stl::vector<uint8_t>&& pack ) {
	m_owned = std::move( pack );
	const bool opened = open( m_owned.data(), m_owned.size() );
	return opened;
}

bool uf::pack::Reader::open( const uint8_t* data, size_t size ) {
	if ( data != m_owned.data() ) m_owned.clear();
	m_filename.clear();
	m_mtime = 0;
	m_memory = data;
	m_memorySize = size;
	if ( size < sizeof(pod::PackHeader) ) { why = "it is cut"; return false; }
	pod::PackHeader header;
	std::memcpy( &header, data, sizeof(header) );
	if ( std::memcmp( header.magic, "UFPK", 4 ) != 0 ) { why = "it is not a pack"; return false; }
	if ( (uint64_t) header.toc + header.tocSize > size ) { why = "its table of contents is cut"; return false; }
	const uf::stl::vector<uint8_t> head( data, data + sizeof(pod::PackHeader) );
	const uf::stl::vector<uint8_t> toc( data + header.toc, data + header.toc + header.tocSize );
	return parse( head, toc );
}

// m_memorySize holds the file's size while this runs, to bounds-check every entry
bool uf::pack::Reader::parse( const uf::stl::vector<uint8_t>& head, const uf::stl::vector<uint8_t>& toc ) {
	m_entries.clear(); m_index.clear(); m_directories.clear();
	std::memcpy( &m_header, head.data(), sizeof(m_header) );
	if ( m_header.version != 1 ) { why = FMT_FORMAT( "it is version {}, not 1", m_header.version ); return false; }
	const uint64_t entriesSize = (uint64_t) m_header.entries * sizeof(pod::PackEntry);
	if ( m_header.strings != m_header.toc + entriesSize || (uint64_t) m_header.toc + m_header.tocSize != (uint64_t) m_header.strings + m_header.stringsSize ) { why = "its table of contents does not add up"; return false; }
	if ( hashOf( toc.data(), toc.size() ) != m_header.hash ) { why = "its table of contents is not what was written"; return false; }

	const char* strings = (const char*) toc.data() + entriesSize;
	auto stringAt = [&]( uint32_t offset, uf::stl::string& out ) {
		if ( offset >= m_header.stringsSize ) return false;
		const char* end = (const char*) std::memchr( strings + offset, '\0', m_header.stringsSize - offset );
		if ( !end ) return false;
		out.assign( strings + offset, end );
		return true;
	};

	uf::stl::reader reader( toc.data(), entriesSize );
	m_entries.resize( m_header.entries );
	for ( size_t i = 0; i < m_entries.size(); ++i ) {
		pod::PackEntry e;
		reader.read( &e );
		auto& entry = m_entries[i];
		if ( !reader.ok() || !stringAt( e.path, entry.path ) || !stringAt( e.variant, entry.variant ) ) { why = FMT_FORMAT( "its entry {} is not readable", i ); return false; }
		entry.format = (Format) e.format;
		entry.compression = (Compression) e.compression;
		entry.flags = e.flags;
		entry.offset = (uint64_t) e.offset * ALIGNMENT;
		entry.stored = e.stored;
		entry.size = e.size;
		entry.hash = e.hash;
		if ( m_memorySize > 0 && entry.offset + entry.stored > m_memorySize ) { why = FMT_FORMAT( "{} is past its end", entry.path ); return false; }
		m_index[::keyOf( entry.path, entry.variant )] = i;
		for ( size_t slash = entry.path.find( '/' ); slash != uf::stl::string::npos; slash = entry.path.find( '/', slash + 1 ) ) m_directories.emplace( entry.path.substr( 0, slash + 1 ) );
	}
	why.clear();
	return true;
}

const uf::pack::Entry* uf::pack::Reader::find( const uf::stl::string& path, const uf::stl::vector<uf::stl::string>& variants ) const {
	for ( const auto& variant : variants ) {
		auto it = m_index.find( ::keyOf( path, variant ) );
		if ( it != m_index.end() ) return &m_entries[it->second];
	}
	return NULL;
}

bool uf::pack::Reader::directory( const uf::stl::string& path ) const {
	if ( path.empty() ) return !m_entries.empty();
	return m_directories.count( path.back() == '/' ? path : path + "/" ) > 0;
}

bool uf::pack::Reader::fetch( uint64_t offset, size_t length, uf::stl::vector<uint8_t>& out ) const {
	if ( m_memory ) {
		if ( offset + length > m_memorySize ) return false;
		out.assign( m_memory + offset, m_memory + offset + length );
		return true;
	}
	if ( length == 0 ) { out.clear(); return true; }
	return uf::vfs::readRange( m_filename, offset, length, out ) && out.size() == length;
}

bool uf::pack::Reader::read( const Entry& entry, uf::stl::vector<uint8_t>& out ) const {
	if ( entry.compression == Compression::NONE ) {
		if ( !fetch( entry.offset, entry.stored, out ) ) return false;
	} else {
		uf::stl::vector<uint8_t> stored;
		if ( !fetch( entry.offset, entry.stored, stored ) ) return false;
		bool decompressed = false;
	#if UF_USE_LZ4
		if ( entry.compression == Compression::LZ4 ) decompressed = ext::lz4::decompressFromMemory( out, stored.data(), stored.size(), entry.size );
	#endif
	#if UF_USE_ZLIB
		if ( entry.compression == Compression::ZLIB ) decompressed = ext::zlib::decompressFromMemory( out, stored.data(), stored.size(), entry.size );
	#endif
		if ( !decompressed ) { out.clear(); return false; }
	}
	if ( out.size() != entry.size || hashOf( out.data(), out.size() ) != entry.hash ) { out.clear(); return false; }
	return true;
}

bool uf::pack::Reader::readRange( const Entry& entry, size_t start, size_t length, uf::stl::vector<uint8_t>& out ) const {
	if ( start >= entry.size ) { out.clear(); return true; }
	length = std::min<size_t>( length, entry.size - start );
	if ( entry.compression == Compression::NONE ) return fetch( entry.offset + start, length, out );
	uf::stl::vector<uint8_t> whole;
	if ( !read( entry, whole ) ) return false;
	out.assign( whole.begin() + start, whole.begin() + start + length );
	return true;
}

// mount

namespace {
	struct PackMount {
		std::shared_ptr<uf::pack::Reader> reader;
		uf::stl::string root; // inside the pack
		uf::stl::string point; // where it is under its prefix (a container's: `dev/world.pack/`)
	};
	inline PackMount& stateOf( pod::Mount& mount ) { return uf::userdata::get<PackMount>( mount.userdata ); }
	// a mount's current reader; the async thread reads while uf::pack::replace swaps it
	std::mutex readersMutex;
	inline std::shared_ptr<uf::pack::Reader> readerOf( pod::Mount& mount ) {
		std::lock_guard<std::mutex> lock( readersMutex );
		return stateOf( mount ).reader;
	}
	// a path under the mount, from its point: false when it is not under it
	inline bool inside( const PackMount& state, const uf::stl::string& path, uf::stl::string& out ) {
		uf::stl::string relative = path; // `dev//world.pack/x` from joining a folder to a name is dev/world.pack/x
		for ( size_t at; ( at = relative.find( "//" ) ) != uf::stl::string::npos; ) relative.erase( at, 1 );
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		if ( state.point.empty() ) { out = relative; return true; }
		if ( relative.compare( 0, state.point.size(), state.point ) == 0 ) { out = relative.substr( state.point.size() ); return true; }
		if ( relative + "/" == state.point ) { out.clear(); return true; } // the container itself, as a folder
		return false;
	}

	// names under the mount are the folder's: meshes.min.bin, but graph.json for graph.msgpack.lz4, read decompressed
	const uf::pack::Entry* entryOf( pod::Mount& mount, const uf::pack::Reader& reader, const uf::stl::string& path ) {
		auto& state = stateOf( mount );
		uf::stl::string relative;
		if ( !inside( state, path, relative ) || relative.empty() ) return NULL;
		const auto name = uf::pack::nameOf( relative );
		if ( name.compression != uf::pack::Compression::NONE || uf::pack::looseOf( name.path, name.variant ) != relative ) return NULL;
		return reader.find( state.root + name.path, { name.variant } );
	}

	bool pack_exists( pod::Mount& mount, const uf::stl::string& file ) {
		const auto reader = readerOf( mount );
		if ( entryOf( mount, *reader, file ) ) return true;
		uf::stl::string relative;
		return inside( stateOf( mount ), file, relative ) && reader->directory( stateOf( mount ).root + relative );
	}
	size_t pack_size( pod::Mount& mount, const uf::stl::string& file ) {
		const auto reader = readerOf( mount );
		const auto* entry = entryOf( mount, *reader, file );
		return entry ? entry->size : 0;
	}
	size_t pack_mtime( pod::Mount& mount, const uf::stl::string& file ) {
		return readerOf( mount )->mtime();
	}
	bool pack_read( pod::Mount& mount, const uf::stl::string& file, uf::stl::vector<uint8_t>& buffer ) {
		const auto reader = readerOf( mount );
		const auto* entry = entryOf( mount, *reader, file );
		return entry && reader->read( *entry, buffer );
	}
	bool pack_readRange( pod::Mount& mount, const uf::stl::string& file, size_t start, size_t length, uf::stl::vector<uint8_t>& buffer ) {
		const auto reader = readerOf( mount );
		const auto* entry = entryOf( mount, *reader, file );
		return entry && reader->readRange( *entry, start, length, buffer );
	}
	bool pack_readRanges( pod::Mount& mount, const uf::stl::string& file, const uf::stl::vector<pod::Range>& ranges, uf::stl::vector<uint8_t>& buffer ) {
		const auto reader = readerOf( mount );
		const auto* entry = entryOf( mount, *reader, file );
		if ( !entry ) return false;
		buffer.clear();
		uf::stl::vector<uint8_t> part;
		for ( const auto& range : ranges ) {
			if ( !reader->readRange( *entry, range.start, range.len, part ) ) return false;
			buffer.insert( buffer.end(), part.begin(), part.end() );
		}
		return true;
	}
	uf::stl::vector<uf::stl::string> pack_list( pod::Mount& mount, const uf::stl::string& directory, const uf::stl::string& extension, bool recursive ) {
		auto& state = stateOf( mount );
		const auto reader = readerOf( mount );
		uf::stl::vector<uf::stl::string> files;
		uf::stl::string relative;
		if ( !inside( state, directory, relative ) ) return files;
		const uf::stl::string under = state.root + relative;
		for ( const auto& entry : reader->entries() ) {
			if ( entry.path.compare( 0, under.size(), under ) != 0 ) continue;
			if ( !recursive && entry.path.find( '/', under.size() ) != uf::stl::string::npos ) continue;
			const auto loose = state.point + uf::pack::looseOf( entry.path.substr( state.root.size() ), entry.variant );
			if ( !extension.empty() && !loose.ends_with( extension ) ) continue;
			files.emplace_back( loose );
		}
		return files;
	}
	uf::stl::string pack_format( pod::Mount& mount, const uf::stl::string& file ) {
		const auto reader = readerOf( mount );
		const auto* entry = entryOf( mount, *reader, file );
		return entry ? uf::pack::formatName( entry->format ) : "";
	}
}

namespace {
	void refreshContainers( const uf::stl::string& written, const std::shared_ptr<uf::pack::Reader>& fresh );
}
bool uf::pack::replace( const uf::stl::string& file, const Writer& writer ) {
	const auto bytes = writer.write();
#if UF_ENV_DREAMCAST
	return uf::io::write( file, bytes.data(), bytes.size() ) == bytes.size();
#else
	const auto beside = file + ".writing";
	if ( uf::io::write( beside, bytes.data(), bytes.size() ) != bytes.size() ) return false;
	std::error_code error;
	std::filesystem::rename( uf::vfs::resolveBase( beside ).c_str(), uf::vfs::resolveBase( file ).c_str(), error );
	if ( error ) { UF_MSG_ERROR( "{} could not be written: {}", file, error.message() ); return false; }
	// mounts get a reader of the new file; one mid-read keeps the old reader until done
	auto fresh = std::make_shared<Reader>();
	if ( !fresh->open( file ) ) { UF_MSG_ERROR( "{} written, but not read back: {}", file, fresh->why ); return false; }
	// resolve each mount's file before taking the lock: the VFS calls back into the pack mounts
	const auto written = uf::io::normalize( uf::vfs::resolveBase( file ) );
	{
		uf::vfs::Lock mounted; // the mounts walked and their readers swapped while none goes
		uf::stl::vector<PackMount*> readers;
		for ( auto& mount : uf::vfs::mounts ) {
			if ( mount.read != ::pack_read ) continue;
			const auto reader = ::readerOf( mount );
			if ( reader && !reader->filename().empty() && uf::io::normalize( uf::vfs::resolveBase( reader->filename() ) ) == written ) readers.emplace_back( &::stateOf( mount ) );
		}
		std::lock_guard<std::mutex> lock( ::readersMutex );
		for ( auto* state : readers ) state->reader = fresh;
	}
	::refreshContainers( written, fresh ); // and its `x.pack/...` folder view
	return true;
#endif
}
size_t uf::pack::strip( const uf::stl::string& file, uint32_t targets, uf::stl::string* why ) {
	if ( !( targets & targets::DREAMCAST ) ) return 0;
	Reader reader;
	if ( !reader.open( file ) ) { if ( why ) *why = reader.why; return 0; }
	const auto& entries = reader.entries();
	const auto folderOf = []( const uf::stl::string& path ) { const auto at = path.rfind( '/' ); return at == uf::stl::string::npos ? uf::stl::string() : path.substr( 0, at + 1 ); };
	const auto stemOf = []( const uf::stl::string& path ) { const auto slash = path.rfind( '/' ), dot = path.rfind( '.' ); return dot == uf::stl::string::npos || ( slash != uf::stl::string::npos && dot < slash ) ? path : path.substr( 0, dot ); };
	// from its graphs: which want whole meshes, which images have a dtex and which don't; an image listed both ways stays
	uf::stl::unordered_set<uf::stl::string> whole, dtexed, undtexed;
	uf::stl::vector<uint8_t> bytes;
	for ( const auto& entry : entries ) {
		if ( !entry.variant.empty() || !( entry.path == "graph.json" || entry.path.ends_with( "/graph.json" ) ) || !reader.read( entry, bytes ) ) continue;
		uf::graph::Manifest graph;
		if ( entry.format == Format::NATIVE ) {
			if ( !graph.fromBytes( bytes ) ) continue;
		} else {
			ext::json::Value json;
			ext::json::DecodingSettings settings;
			settings.encoding = entry.format == Format::MSGPACK ? "msgpack" : "json";
			ext::json::decode( json, bytes, settings );
			if ( !graph.fromJson( json ) ) continue;
		}
		const auto folder = folderOf( entry.path );
		// an export whose import says `graph.renderer.minified` false is read whole, whoever loads it (the reader takes the export's word)
		if ( graph.imported ) {
			auto layers = graph.imported->chain();
			std::reverse( layers.begin(), layers.end() );
			bool minified = true;
			uf::description::read( layers, "graph.renderer.minified", minified );
			if ( !minified ) whole.insert( folder );
		}
		for ( const auto& image : graph.images ) {
			if ( image.filename.empty() || image.filename.find( "://" ) != uf::stl::string::npos ) continue;
			( image.dtex ? dtexed : undtexed ).insert( folder + image.filename );
		}
	}
	const auto has = [&]( const uf::stl::string& path, const uf::stl::string& variant ) { return reader.find( path, { variant } ) != NULL; };
	Writer writer;
	writer.targets = reader.header().targets | targets;
	size_t left = 0;
	for ( const auto& entry : entries ) {
		bool leave = false;
		if ( entry.variant.empty() ) {
			const auto extension = uf::string::lowercase( uf::io::extension( entry.path ) );
			const auto name = uf::io::filename( entry.path );
			if ( has( entry.path, "dtex" ) ) leave = true;
			else if ( name.starts_with( "meshes" ) && has( entry.path, "min" ) && !whole.count( folderOf( entry.path ) ) ) leave = true;
			else if ( dtexed.count( entry.path ) && !undtexed.count( entry.path ) ) leave = true;
			else if ( ( extension == "png" || extension == "jpg" ) && has( stemOf( entry.path ) + ".dtex", "" ) ) leave = true;
			else if ( ( extension == "ogg" || extension == "wav" ) && has( stemOf( entry.path ) + ".adp", "" ) ) leave = true;
		}
		if ( leave ) { ++left; continue; }
		if ( !reader.read( entry, bytes ) ) { if ( why ) *why = FMT_FORMAT( "{} could not be read", entry.path ); return 0; }
		writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags );
	}
	if ( !left ) return 0;
	if ( !uf::pack::replace( file, writer ) ) { if ( why ) *why = "it could not be written"; return 0; }
	return left;
}
uf::stl::string uf::pack::stripFolder( const uf::stl::string& folder, uint32_t targets ) {
	if ( !( targets & targets::DREAMCAST ) ) return "nothing is left out for no target";
	const uf::stl::string base = folder.empty() || folder.back() == '/' ? folder : folder + "/";
	uf::stl::string prefix, relative;
	uf::io::splitUri( folder, prefix, relative );
	if ( !relative.empty() && relative.back() != '/' ) relative += '/';
	size_t entries = 0, files = 0, packs = 0, before = 0, after = 0;
	uf::stl::vector<uf::stl::string> notes;
	uf::stl::unordered_set<uf::stl::string> seen; // a file listed by more than one mount
	for ( const auto& path : uf::vfs::list( folder, "", true ) ) {
		if ( path.compare( 0, relative.size(), relative ) != 0 ) continue; // another mount's, under another base
		const auto listed = path.substr( relative.size() );
		if ( !seen.insert( listed ).second ) continue;
		if ( listed.starts_with( "cache/" ) || listed.starts_with( "configs/" ) ) continue;
		const auto file = base + listed;
		const auto extension = uf::string::lowercase( uf::io::extension( listed, -1 ) );
		if ( extension == "pack" ) {
			const size_t size = uf::vfs::size( file );
			uf::stl::string why;
			const size_t left = uf::pack::strip( file, targets, &why );
			if ( !why.empty() ) notes.emplace_back( FMT_FORMAT( "{}: {}", listed, why ) );
			if ( left ) { entries += left; ++packs; before += size; after += uf::vfs::size( file ); }
			continue;
		}
		// loose: dropped for a sibling or a cached conversion, where the Dreamcast looks per uf::io::preferred; the cache is staged
		const bool image = extension == "png" || extension == "jpg", sound = extension == "ogg" || extension == "wav";
		if ( !image && !sound ) continue;
		const auto other = uf::io::replace_extension( listed, image ? "dtex" : "adp" );
		const bool beside = uf::io::exists( base + other ), cached = uf::vfs::exists( uf::io::normalize( "cache://" + uf::io::locate( uf::vfs::uriOf( other ) ) ) ) && uf::io::exists( base + "cache/" );
		if ( !beside && !cached ) continue;
		const size_t size = uf::vfs::size( file );
		if ( std::remove( uf::vfs::resolveBase( file ).c_str() ) != 0 ) { notes.emplace_back( FMT_FORMAT( "{} could not be taken out", listed ) ); continue; }
		++files; before += size;
	}
	uf::stl::string out = FMT_FORMAT( "{} entries of {} packs ({} KiB to {} KiB) and {} loose files left out", entries, packs, before / 1024, after / 1024, files );
	for ( const auto& s : notes ) out += "\n  " + s;
	return out;
}
bool uf::pack::update( const uf::stl::string& file, const uf::stl::unordered_map<uf::stl::string, uf::stl::string>& files ) {
	uf::stl::unordered_map<uf::stl::string, Put> entries;
	for ( const auto& [ loose, text ] : files ) entries[loose] = { uf::stl::vector<uint8_t>( text.begin(), text.end() ), nameOf( loose ).format };
	return update( file, entries );
}
bool uf::pack::update( const uf::stl::string& file, const uf::stl::unordered_map<uf::stl::string, Put>& files ) {
	Reader reader;
	if ( !reader.open( file ) ) { UF_MSG_ERROR( "{}: {}", file, reader.why ); return false; }
	Writer writer;
	writer.targets = reader.header().targets;
	uf::stl::vector<uint8_t> bytes;
	for ( const auto& entry : reader.entries() ) {
		if ( !reader.read( entry, bytes ) ) { UF_MSG_ERROR( "{}: {} could not be read", file, entry.path ); return false; }
		writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags );
	}
	for ( const auto& [ loose, put ] : files ) {
		const auto name = nameOf( loose );
		const bool metadata = put.format == Format::JSON || put.format == Format::MSGPACK;
		writer.put( name.path, put.bytes.data(), put.bytes.size(), put.format, metadata ? Compression::LZ4 : Compression::NONE, name.variant, name.path.ends_with( ".bin" ) ? flags::RANGED : 0 );
	}
	return replace( file, writer );
}

pod::Mount uf::pack::mount( const uf::stl::string& uri, const std::shared_ptr<Reader>& reader, const uf::stl::string& root, int priority ) {
	uf::stl::string prefix, path;
	uf::io::splitUri( uri, prefix, path );

	pod::Mount mount;
	mount.prefix = prefix;
	mount.path = ( reader->filename().empty() ? FMT_FORMAT( "{}", (const void*) reader.get() ) : reader->filename() ) + "#" + root;
	mount.priority = priority;
	mount.userdata = uf::userdata::create<PackMount>( PackMount{ reader, root.empty() || root.back() == '/' ? root : root + "/", path.empty() || path.back() == '/' ? path : path + "/" } );
	mount.exists = ::pack_exists;
	mount.size = ::pack_size;
	mount.mtime = ::pack_mtime;
	mount.read = ::pack_read;
	mount.readRange = ::pack_readRange;
	mount.readRanges = ::pack_readRanges;
	mount.list = ::pack_list;
	mount.format = ::pack_format;
	return mount;
}

uf::stl::vector<uf::vfs::Mount> uf::pack::mountRoot( const std::shared_ptr<Reader>& reader, int priority, bool temp ) {
	uf::stl::vector<uf::vfs::Mount> mounted;
	mounted.reserve( uf::vfs::schemes.size() ); // a handle copied on growth would unmount a temporary one
	for ( const auto& scheme : uf::vfs::schemes ) {
		mounted.emplace_back( uf::vfs::mount( mount( scheme.prefix, reader, scheme.folder, scheme.folder.empty() ? priority - 50 : priority ) ) );
		mounted.back().temp = temp; // set after the copy: the destroyed temporary would unmount it
	}
	return mounted;
}

#if UF_ENV_DREAMCAST
	#define UF_ADDONS "/cd/addons/"
#else
	#define UF_ADDONS "./addons/"
#endif

uf::stl::vector<uf::stl::string> uf::pack::mountAddons() {
	static bool mounted = false;
	uf::stl::vector<uf::stl::string> names;
	if ( mounted ) return names;
	mounted = true;

	uf::vfs::mount( uf::vfs::createDiskMount( "addons://" UF_ADDONS, 0 ) );
	uf::stl::vector<uf::stl::string> folders, packs;
	for ( const auto& file : uf::vfs::list( "addons://", "", true ) ) {
		const size_t slash = file.find( '/' );
		if ( slash != uf::stl::string::npos ) {
			const auto folder = file.substr( 0, slash );
			if ( std::find( folders.begin(), folders.end(), folder ) == folders.end() ) folders.emplace_back( folder );
		} else if ( file.ends_with( ".pack" ) ) packs.emplace_back( file );
	}
	names = folders;
	names.insert( names.end(), packs.begin(), packs.end() );
	std::sort( names.begin(), names.end() );

	int priority = 300;
	for ( const auto& name : names ) {
		if ( name.ends_with( ".pack" ) ) {
			auto reader = std::make_shared<Reader>();
			if ( !reader->open( "addons://" + name ) ) { UF_MSG_ERROR( "addon {} is not mounted: {}", name, reader->why ); continue; }
			mountRoot( reader, priority++ );
		} else {
			uf::vfs::mountRoot( UF_ADDONS + name, priority++ );
		}
		UF_MSG_INFO( "addon {} mounted", name );
	}
	return names;
}

// containers: a pack read as a folder of its own name
namespace {
	struct Container {
		std::shared_ptr<uf::pack::Reader> reader; // NULL: not a pack
		pod::Mount mount;
		size_t mtime = 0;
	};
	std::mutex containersMutex;
	// by the pack's path; the VFS holds a container's mount by address, so a replaced one is retired, not freed
	uf::stl::unordered_map<uf::stl::string, std::unique_ptr<Container>> containers;
	uf::stl::vector<std::unique_ptr<Container>> retired;

	Container* containerAt( const uf::stl::string& uri ) {
		std::lock_guard<std::mutex> lock( containersMutex );
		auto it = containers.find( uri );
	#if UF_ENV_DREAMCAST
		if ( it != containers.end() ) return it->second.get(); // a disc does not change
	#else
		// a missing or non-pack file is opened again once it is written
		if ( it != containers.end() && uf::vfs::mtime( uri ) == it->second->mtime ) return it->second.get();
	#endif
		auto container = std::make_unique<Container>();
		container->mtime = uf::vfs::mtime( uri );
		auto reader = std::make_shared<uf::pack::Reader>();
		if ( uf::vfs::exists( uri ) && reader->open( uri ) ) {
			container->reader = reader;
			container->mount = uf::pack::mount( uri, reader, "", 0 );
		} else if ( uf::vfs::exists( uri ) ) {
			UF_MSG_ERROR( "{} is not read as a pack: {}", uri, reader->why );
		}
		if ( it != containers.end() ) retired.emplace_back( std::move( it->second ) );
		auto& slot = containers[uri];
		slot = std::move( container );
		return slot.get();
	}

	// after uf::pack::replace: the container's reader and its own mount's become the new one
	void refreshContainers( const uf::stl::string& written, const std::shared_ptr<uf::pack::Reader>& fresh ) {
		std::lock_guard<std::mutex> lock( containersMutex );
		for ( auto& [ uri, container ] : containers ) {
			if ( uf::io::normalize( uf::vfs::resolveBase( uri ) ) != written ) continue;
			if ( !container->reader ) { container->mtime = 0; continue; } // not a pack until now: reopened on next use
			container->reader = fresh;
			container->mtime = uf::vfs::mtime( uri );
			std::lock_guard<std::mutex> readers( ::readersMutex );
			::stateOf( container->mount ).reader = fresh; // a private mount that `x.pack/...` reads go through
		}
	}
	pod::Mount* resolveContainer( const uf::stl::string& prefix, const uf::stl::string& relative ) {
		const size_t at = relative.find( ".pack/" ); // `world.pack` alone is the file
		if ( at == uf::stl::string::npos ) return NULL;
		auto* container = containerAt( uf::io::normalize( prefix + relative.substr( 0, at + 5 ) ) );
		return container && container->reader ? &container->mount : NULL;
	}
	static uf::StaticInitialization Containers( []{ uf::vfs::container = ::resolveContainer; } );
}

std::shared_ptr<uf::pack::Reader> uf::pack::containerOf( const uf::stl::string& uri ) {
	auto* container = ::containerAt( uri );
	return container ? container->reader : NULL;
}

const uf::property::Table& uf::pack::Manifest::properties() {
	using Self = uf::pack::Manifest;
	static const auto table = uf::property::table<Self>( "manifest", {
		UF_PROPERTY( name, "name", "its name" ),
		UF_PROPERTY( root, "root", "what loading it loads" ),
		UF_PROPERTY( scene, "scene", "what loading it as a scene loads; a save's: the scene's name" ),
		UF_PROPERTY( map, "map", "a save's: that scene's map" ),
		UF_PROPERTY( icon, "icon", "its image" ),
		UF_PROPERTY( time, "time", "a save's: when, seconds since 1970" ),
		UF_PROPERTY( size, "size", "a material's repeat, metres" ),
		UF_PROPERTY( dtex, "dtex", "a material's slots' Dreamcast formats" ),
	} );
	return table;
}
bool uf::pack::manifestOf( const uf::stl::string& uri, Manifest& manifest ) {
	manifest = Manifest{};
	uf::stl::vector<uint8_t> bytes;
	Format format = Format::JSON;
	if ( const auto reader = uf::string::lowercase( uf::io::extension( uri, -1 ) ) == "pack" ? containerOf( uri ) : NULL ) {
		const auto* entry = reader->find( "pack.json" );
		if ( !entry || !reader->read( *entry, bytes ) ) return false;
		format = (Format) entry->format;
	} else if ( !uf::vfs::read( uri + "/pack.json", bytes ) ) return false;
	if ( format == Format::NATIVE ) {
		if ( ::manifestFrom( bytes, manifest ) ) return true;
		UF_MSG_ERROR( "{}: its pack.json is of another form (its bytes are not this build's): export it again", uri );
		manifest = Manifest{};
		return false;
	}
	ext::json::Value json;
	ext::json::DecodingSettings settings;
	settings.encoding = format == Format::MSGPACK ? "msgpack" : "json";
	ext::json::decode( json, bytes, settings );
	if ( !ext::json::isObject( json ) ) return false;
	uf::property::load( Manifest::properties(), &manifest, json );
	return true;
}
namespace {
	// a path as the folders it names are, its `..` taken out: scene://waterstep/../dev/x is scene://dev/x
	uf::stl::string collapsed( const uf::stl::string& uri ) {
		uf::stl::string prefix, relative;
		uf::io::splitUri( uf::io::normalize( uri ), prefix, relative );
		uf::stl::vector<uf::stl::string> parts;
		for ( const auto& part : uf::string::split( relative, "/" ) ) {
			if ( part.empty() || part == "." ) continue;
			if ( part == ".." && !parts.empty() && parts.back() != ".." ) parts.pop_back();
			else parts.emplace_back( part );
		}
		uf::stl::string out = prefix;
		for ( size_t i = 0; i < parts.size(); ++i ) out += ( i ? "/" : "" ) + parts[i];
		return out + ( relative.ends_with( "/" ) && !parts.empty() ? "/" : "" );
	}
}
uf::stl::string uf::pack::ofScene( const uf::stl::string& name, const uf::stl::string& folder, const uf::stl::string& map, bool packed, const uf::stl::string& from ) {
	if ( packed && !from.empty() ) return from;
	if ( !map.empty() && ( uf::vfs::layoutOf( map ).empty() || ::collapsed( map ).starts_with( ::collapsed( folder ) ) ) ) return uf::asset::exportOf( map, packed );
	auto base = uf::string::lowercase( name );
	if ( base.ends_with( ".pack" ) ) base.resize( base.size() - 5 );
	if ( base.empty() ) return "";
	return uf::io::normalize( "scene://" + base + ( packed ? ".pack" : "/graph.json" ) );
}
uf::stl::vector<uint8_t> uf::pack::bytesOf( const Manifest& manifest ) {
	uf::stl::writer w;
	w.u32( ::MANIFEST_MAGIC );
	w.u16( ::MANIFEST_VERSION );
	w.u16( 0 );
	uf::property::packAll( Manifest::properties(), &manifest, w );
	return w.data();
}
uf::stl::string uf::pack::jsonOf( const Manifest& manifest ) {
	ext::json::Value json;
	uf::property::save( Manifest::properties(), &manifest, json );
	return ext::json::encode( json, ext::json::EncodingSettings{ .pretty = true } );
}

uf::stl::string uf::pack::rootOf( const uf::stl::string& uri ) {
	const auto reader = containerOf( uri );
	if ( !reader ) return "";
	uf::stl::string root;
	if ( Manifest manifest; manifestOf( uri, manifest ) ) root = manifest.root;
	if ( root.empty() && reader->find( "graph.json" ) ) root = "graph.json";
	if ( root.empty() ) for ( const auto& entry : reader->entries() ) if ( entry.flags & flags::PREFAB ) { root = looseOf( entry.path, entry.variant ); break; }
	return root.empty() ? "" : uri + "/" + root;
}

// a collector: what is written under it goes into a writer
namespace {
	struct Collecting {
		std::shared_ptr<uf::pack::Collector> collector;
	};
	inline uf::pack::Collector& collectorOf( pod::Mount& mount ) { return *uf::userdata::get<Collecting>( mount.userdata ).collector; }

	size_t collect_write( pod::Mount& mount, const uf::stl::string& file, const void* data, size_t size ) {
		auto& collector = collectorOf( mount );
		// `export0:///meshes.bin`: the relative path, without slashes left by joining a folder to a name
		uf::stl::string path = file;
		while ( !path.empty() && path.front() == '/' ) path.erase( 0, 1 );
		for ( size_t at; ( at = path.find( "//" ) ) != uf::stl::string::npos; ) path.erase( at, 1 );
		const auto name = uf::pack::nameOf( path );
		// metadata written compressed has no size to decompress to; the pack compresses it itself
		if ( name.compression != uf::pack::Compression::NONE ) { UF_MSG_ERROR( "{}: written compressed into a pack, which compresses it itself", path ); return 0; }
		const bool buffer = name.path.ends_with( ".bin" );
		const bool metadata = name.format == uf::pack::Format::JSON || name.format == uf::pack::Format::MSGPACK;
		std::lock_guard<std::mutex> lock( collector.mutex );
		return collector.writer.put( name.path, data, size, name.format, metadata ? uf::pack::Compression::LZ4 : uf::pack::Compression::NONE, name.variant, buffer ? uf::pack::flags::RANGED : 0 ) ? size : 0;
	}
	bool collect_mkdir( pod::Mount&, const uf::stl::string& ) { return true; }
	bool collect_exists( pod::Mount& mount, const uf::stl::string& file ) { return false; }
}

pod::Mount uf::pack::collect( const uf::stl::string& uri, const std::shared_ptr<Collector>& collector ) {
	uf::stl::string prefix, path;
	uf::io::splitUri( uri, prefix, path );
	pod::Mount mount;
	mount.prefix = prefix;
	mount.path = FMT_FORMAT( "collecting#{}", (const void*) collector.get() );
	mount.priority = 0;
	mount.userdata = uf::userdata::create<Collecting>( Collecting{ collector } );
	mount.exists = ::collect_exists;
	mount.write = ::collect_write;
	mount.mkdir = ::collect_mkdir;
	return mount;
}

// the console's `pack`
namespace {
	uf::stl::string command( const uf::stl::vector<uf::stl::string>& arguments ) {
		if ( arguments.size() == 2 && arguments[0] == "list" ) {
			uf::pack::Reader reader;
			if ( !reader.open( arguments[1] ) ) return FMT_FORMAT( "{}: {}", arguments[1], reader.why );
			std::stringstream out;
			size_t stored = 0, size = 0;
			for ( const auto& entry : reader.entries() ) {
				out << entry.path << ( entry.variant.empty() ? "" : " [" + entry.variant + "]" ) << ": " << ::nameOf( entry.format ) << ", " << entry.size << " bytes";
				if ( entry.compression != uf::pack::Compression::NONE ) out << " (" << entry.stored << " as " << ::nameOf( entry.compression ) << ")";
				if ( entry.flags & uf::pack::flags::RANGED ) out << ", ranged";
				if ( entry.flags & uf::pack::flags::PREFAB ) out << ", prefab";
				out << "\n";
				stored += entry.stored; size += entry.size;
			}
			out << reader.entries().size() << " entries, " << size << " bytes (" << stored << " stored)";
			return out.str();
		}
		if ( arguments.size() >= 2 && arguments[0] == "unpack" ) {
			const auto folder = arguments.size() > 2 ? arguments[2] : arguments[1].substr( 0, arguments[1].size() - ( uf::string::lowercase( arguments[1] ).ends_with( ".pack" ) ? 5 : 0 ) );
			const size_t written = uf::pack::unpack( arguments[1], folder );
			return FMT_FORMAT( "{}: {} files", folder, written );
		}
		if ( arguments.size() >= 2 && arguments[0] == "strip" ) {
			const uint32_t targets = arguments.size() > 2 && arguments[2] != "dreamcast" ? 0 : uf::pack::targets::DREAMCAST;
			if ( uf::string::lowercase( uf::io::extension( arguments[1], -1 ) ) != "pack" ) return uf::pack::stripFolder( arguments[1], targets );
			uf::stl::string why;
			const size_t left = uf::pack::strip( arguments[1], targets, &why );
			return why.empty() ? FMT_FORMAT( "{}: {} entries left out", arguments[1], left ) : FMT_FORMAT( "{}: {}", arguments[1], why );
		}
		if ( arguments.size() == 2 ) {
			uf::pack::Writer writer;
			const size_t added = writer.addFolder( arguments[0] );
			if ( !added ) return FMT_FORMAT( "nothing to pack in {}", arguments[0] );
			const auto bytes = writer.write();
			if ( uf::io::write( arguments[1], bytes.data(), bytes.size() ) != bytes.size() ) return FMT_FORMAT( "{} could not be written", arguments[1] );
			return FMT_FORMAT( "{}: {} entries, {} bytes", arguments[1], added, bytes.size() );
		}
		return "pack <folder> <file> | pack unpack <file> [folder] | pack list <file> | pack strip <file|folder> [dreamcast]";
	}
	static uf::StaticInitialization PackCommand( []{
		uf::console::registerCommand( "pack", "pack <folder> <file> | pack unpack <file> [folder] | pack list <file> | pack strip <file|folder> [dreamcast] (what the Dreamcast never reads left out)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string { return command( arguments ); });
	});
}
