// Source's choreographed scenes as the engine's timelines, following game/shared/choreoscene.cpp's, choreoevent.cpp's, choreoactor.cpp's and
// choreochannel.cpp's RestoreFromBuffer and scenefilecache/SceneFileCache.cpp
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/scenes.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/io/lzma.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/init/init.h>

#include <cstring>
#include <mutex>

namespace {
	// the images' header: "VSIF", 2, scenes, strings, where the scenes' entries are; then the strings' places; each entry the CRC of its name
	// (lowercase, backslashes), where its data is and how long, where its summary is
	template<typename T> T at( const limen::stl::vector<uint8_t>& bytes, size_t offset ) { T v{}; if ( offset + sizeof( T ) <= bytes.size() ) std::memcpy( &v, bytes.data() + offset, sizeof( T ) ); return v; }
	uint32_t crc32( const limen::stl::string& text ) {
		uint32_t crc = 0xFFFFFFFFu;
		for ( unsigned char c : text ) { crc ^= c; for ( int k = 0; k < 8; ++k ) crc = ( crc >> 1 ) ^ ( 0xEDB88320u & ( 0u - ( crc & 1u ) ) ); }
		return ~crc;
	}
	// a binary scene ("bvcd", 4): its events with no actor, its actors' channels' events, its ramp; strings as the image's by index
	struct Reader {
		const limen::stl::vector<uint8_t>& bytes; const limen::stl::vector<uint8_t>& image;
		size_t at = 0; bool bad = false;
		template<typename T> T get() { if ( at + sizeof( T ) > bytes.size() ) { bad = true; at = bytes.size(); return T{}; } T v; std::memcpy( &v, bytes.data() + at, sizeof( T ) ); at += sizeof( T ); return v; }
		limen::stl::string string() {
			const int16_t index = get<int16_t>();
			const int32_t count = ::at<int32_t>( image, 12 );
			if ( index < 0 || index >= count ) return "";
			const uint32_t place = ::at<uint32_t>( image, 20 + 4 * (size_t) index );
			if ( place >= image.size() ) return "";
			const char* text = (const char*) image.data() + place;
			return limen::stl::string( text, strnlen( text, image.size() - place ) );
		}
		void ramp() { const uint8_t n = get<uint8_t>(); for ( int i = 0; i < n; ++i ) { get<float>(); get<uint8_t>(); } }
	};
	enum Type : int8_t { LOOKAT = 3, MOVETO = 4, SPEAK = 5, GESTURE = 6, SEQUENCE = 7, FACE = 8, FIRETRIGGER = 9, LOOP = 12 };
	void event( Reader& r, const limen::stl::string& actor, limen::timeline::Timeline& out ) {
		const int8_t type = r.get<int8_t>();
		r.string(); // (its name)
		const float start = r.get<float>(), end = r.get<float>();
		const auto parameters = r.string();
		const auto parameters2 = r.string(); // (a move's style: Walk, Run)
		r.string();
		r.ramp();
		r.get<uint8_t>(); r.get<float>(); // (its flags, its distance to its target)
		for ( int n = r.get<uint8_t>(), i = 0; i < n; ++i ) { r.string(); r.get<uint8_t>(); } // (relative tags)
		for ( int n = r.get<uint8_t>(), i = 0; i < n; ++i ) { r.string(); r.get<uint8_t>(); } // (timing tags)
		for ( int kind = 0; kind < 2; ++kind ) for ( int n = r.get<uint8_t>(), i = 0; i < n; ++i ) { r.string(); r.get<uint16_t>(); } // (absolute tags)
		if ( type == GESTURE ) r.get<float>();
		if ( r.get<int8_t>() == 1 ) { r.string(); r.string(); } // (a relative tag it waits on)
		for ( int tracks = r.get<uint8_t>(), t = 0; t < tracks; ++t ) { // (flex tracks)
			r.string();
			const uint8_t flags = r.get<uint8_t>();
			r.get<float>(); r.get<float>();
			for ( int n = r.get<int16_t>(), i = 0; i < n; ++i ) { r.get<float>(); r.get<uint8_t>(); r.get<uint16_t>(); }
			if ( flags & 2 ) for ( int n = r.get<uint16_t>(), i = 0; i < n; ++i ) { r.get<float>(); r.get<uint8_t>(); r.get<uint16_t>(); }
		}
		if ( type == LOOP ) r.get<int8_t>();
		limen::stl::string token;
		if ( type == SPEAK ) { r.get<int8_t>(); token = r.string(); r.get<int8_t>(); }
		if ( r.bad ) return;
		if ( type == SPEAK && !parameters.empty() ) {
			limen::timeline::Event said;
			said.kind = limen::timeline::Event::SAY;
			said.start = start; said.end = end; said.actor = actor;
			said.what = "script:" + parameters;
			said.caption = ext::valve::caption( token.empty() ? parameters : token );
			out.events.emplace_back( std::move( said ) );
		} else if ( ( type == SEQUENCE || type == GESTURE || type == MOVETO || type == FACE || type == LOOKAT ) && !parameters.empty() && !actor.empty() ) {
			// an actor's part: a sequence played once, a gesture laid over what it plays, a move to a target (walking or running), a turn to face
			// one, a look at one
			limen::timeline::Event part;
			part.kind = type == MOVETO ? limen::timeline::Event::MOVE : type == FACE ? limen::timeline::Event::FACE : type == LOOKAT ? limen::timeline::Event::LOOK : limen::timeline::Event::PLAY;
			part.start = start; part.end = end; part.actor = actor;
			part.what = limen::string::trim( parameters );
			part.number = ( type == MOVETO && limen::string::lowercase( parameters2 ).find( "run" ) != limen::stl::string::npos ) || type == GESTURE ? 1.0f : 0.0f;
			out.events.emplace_back( std::move( part ) );
		} else if ( type == FIRETRIGGER ) {
			limen::timeline::Event fired;
			fired.kind = limen::timeline::Event::FIRE;
			fired.start = start; fired.actor = actor;
			fired.what = limen::string::trim( parameters );
			out.events.emplace_back( std::move( fired ) );
		}
	}

	struct Images {
		std::mutex mutex;
		bool read = false;
		limen::stl::vector<limen::stl::vector<uint8_t>> images; // each mounted game's, in mount order
		bool captioned = false;
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> captions; // by token, lowercase; the first read wins
	};
	Images& images() { static auto* instance = new Images; return *instance; }
	// a file of each game's archives that has it, in mount order
	limen::stl::vector<limen::stl::vector<uint8_t>> eachGames( const limen::stl::string& file ) {
		limen::stl::vector<limen::stl::vector<uint8_t>> out;
		limen::stl::string prefix, relative;
		limen::io::splitUri( "valve://scenes", prefix, relative );
		limen::vfs::Lock mounted;
		for ( auto& mount : limen::vfs::mounts ) {
			if ( mount.prefix != prefix || !mount.exists || !mount.read || !mount.exists( mount, file ) ) continue;
			limen::stl::vector<uint8_t> bytes;
			if ( mount.read( mount, file, bytes ) && !bytes.empty() ) out.emplace_back( std::move( bytes ) );
		}
		return out;
	}
}

bool ext::valve::sceneOf( const limen::stl::vector<uint8_t>& image, const limen::stl::string& name, limen::timeline::Timeline& out ) {
	if ( image.size() < 20 || std::memcmp( image.data(), "VSIF", 4 ) != 0 ) return false;
	const int32_t scenes = ::at<int32_t>( image, 8 ), entries = ::at<int32_t>( image, 16 );
	// its name as the image keys it: lowercase, backslashed
	auto key = limen::string::lowercase( limen::string::replace( name, "/", "\\" ) );
	if ( !key.starts_with( "scenes\\" ) ) key = "scenes\\" + key;
	const uint32_t crc = ::crc32( key );
	int32_t lo = 0, hi = scenes - 1, found = -1;
	while ( lo <= hi ) {
		const int32_t middle = ( lo + hi ) / 2;
		const uint32_t probe = ::at<uint32_t>( image, (size_t) entries + (size_t) middle * 16 );
		if ( crc < probe ) hi = middle - 1; else if ( crc > probe ) lo = middle + 1; else { found = middle; break; }
	}
	if ( found < 0 ) return false;
	const size_t entry = (size_t) entries + (size_t) found * 16;
	const int32_t offset = ::at<int32_t>( image, entry + 4 ), length = ::at<int32_t>( image, entry + 8 );
	if ( offset < 0 || length <= 0 || (size_t) offset + length > image.size() ) return false;
	limen::stl::vector<uint8_t> bytes;
	if ( !limen::lzma::decodeValve( image.data() + offset, length, bytes ) ) bytes.assign( image.begin() + offset, image.begin() + offset + length );
	if ( bytes.size() < 9 || std::memcmp( bytes.data(), "bvcd", 4 ) != 0 ) return false;
	Reader r{ bytes, image };
	r.at = 9; // ("bvcd", its version, its CRC)
	for ( int n = r.get<uint8_t>(), i = 0; i < n && !r.bad; ++i ) ::event( r, "", out );
	for ( int actors = r.get<uint8_t>(), a = 0; a < actors && !r.bad; ++a ) {
		const auto actor = r.string();
		for ( int channels = r.get<uint8_t>(), c = 0; c < channels && !r.bad; ++c ) {
			r.string();
			for ( int n = r.get<uint8_t>(), i = 0; i < n && !r.bad; ++i ) ::event( r, actor, out );
			r.get<int8_t>();
		}
		r.get<int8_t>();
	}
	r.ramp();
	r.get<uint8_t>();
	return !r.bad;
}
bool ext::valve::scene( const limen::stl::string& name, limen::timeline::Timeline& out ) {
	auto& cache = ::images();
	{
		std::lock_guard<std::mutex> lock( cache.mutex );
		if ( !cache.read ) { cache.read = true; cache.images = ::eachGames( "scenes/scenes.image" ); }
	}
	for ( const auto& image : cache.images ) {
		limen::timeline::Timeline read;
		if ( ext::valve::sceneOf( image, name, read ) ) { out = std::move( read ); return true; }
	}
	return false;
}
limen::stl::string ext::valve::caption( const limen::stl::string& token ) {
	auto& cache = ::images();
	std::lock_guard<std::mutex> lock( cache.mutex );
	if ( !cache.captioned ) {
		cache.captioned = true;
		for ( const auto& bytes : ::eachGames( "resource/closecaption_english.txt" ) ) {
			ext::valve::KeyValues root;
			ext::valve::parseKeyValues( root, ext::valve::utf8Of( bytes ) );
			const auto* lang = root.find( "lang" );
			const auto* tokens = lang ? lang->find( "Tokens" ) : NULL;
			if ( tokens ) for ( const auto& entry : tokens->children ) if ( !entry.block ) cache.captions.emplace( limen::string::lowercase( entry.key ), entry.value );
		}
	}
	const auto found = cache.captions.find( limen::string::lowercase( token ) );
	return found != cache.captions.end() ? found->second : limen::stl::string();
}

// the engine's timelines of them, by name (a logic_choreographed_scene's SceneFile)
static limen::init::Registration valveScenes( []{ limen::timeline::sources( "valve", []( const limen::stl::string& name, limen::timeline::Timeline& out ) { return ext::valve::scene( name, out ); } ); },
	[]{ limen::timeline::sources( "valve", {} ); } );
#endif
