#include <limen/engine/asset/pack.h>
#include <limen/engine/asset/asset.h>
#include <cctype>
#include <climits>
#include <functional>
#include <iomanip>
#include <sys/stat.h>
#include <fstream>

#include <limen/utils/image/image.h>
#include <limen/utils/audio/audio.h>
#include <limen/ext/json/json.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/string/io.h>
#include <limen/utils/string/hash.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/property.h>
#include <limen/ext/lua/lua.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/ext/texconv/texconv.h>

#include <mutex>

namespace {
	bool retrieve( const limen::stl::string& url, const limen::stl::string& filename, const limen::stl::string& hash = "" ) {
		limen::Http http = limen::http::get( url );
		if ( http.code < 200 || http.code > 300 ) {
			LIMEN_MSG_ERROR("HTTP Error {} on GET {}", http.code, url);
			return false;
		}

		limen::stl::string actual = hash;
		if ( hash != "" && (actual = limen::string::sha256(url)) != hash ) {
			LIMEN_MSG_ERROR("HTTP hash mismatch on GET {}: expected {}, got {}", url, hash, actual);
			return false;
		}

		limen::io::write( "./" + filename, http.response );
		return true;
	}

	namespace jobs {
		std::mutex mutex;
		limen::asset::Job::container_t queue;
		limen::asset::Job::container_t finished;
	};

	namespace io_read {
		std::mutex mutex;
		limen::asset::Read::container_t queue;
		limen::asset::Read::container_t finished;
	};

	namespace io_stream {
		std::mutex mutex;
		limen::asset::Stream::container_t queue;
		limen::asset::Stream::container_t finished;
	};
}

// limen::asset limen::asset::masterAssetLoader;
bool limen::asset::assertionLoad = true;
bool limen::asset::asyncQueue = true;
bool limen::asset::deferQueues = false;
limen::stl::unordered_map<limen::stl::string, limen::asset::userdata_t> limen::asset::map;
std::recursive_mutex limen::asset::mutex;
ext::json::Value limen::asset::metadata;

void limen::asset::processQueue() {
	STATIC_THREAD_LOCAL(limen::asset::Job::container_t, jobs);
	limen::asset::Job::container_t finishedJobs;

	::jobs::mutex.lock();
	std::swap( jobs, ::jobs::queue );
	std::swap( finishedJobs, ::jobs::finished );
	::jobs::mutex.unlock();
	
	if ( jobs.empty() && finishedJobs.empty() ) return;

	// callbacks are the requesters' hooks, run here on the main thread in the scene's tick, never the async thread
	for ( auto& job : finishedJobs ) {
		if ( !job.failed ) limen::hook::call( job.callback, job.payload );
		else if ( auto* entity = limen::Entity::find( job.payload.object.uid ) ) entity->callHook( "asset:Failed.%UID%", job.payload );
	}

	// to-do: check if const char* overload works again
	auto tasks = limen::thread::schedule( limen::stl::string( limen::asset::asyncQueue ? limen::thread::asyncThreadName : limen::thread::mainThreadName ), false );
	for ( auto& job : jobs ) tasks.queue([=]{
		auto callback = job.callback;
		auto type = job.type;
		auto payload = job.payload;

		if ( payload.filename == "" || callback == "" ) return;

		limen::stl::string filename = type == "cache" ? limen::asset::cache(payload) : limen::asset::load(payload);

		if ( callback != "" && filename != "" ) {
			auto finished = job;
			finished.payload.product = std::move( payload.product ); // the loader's result, handed to the main thread
			::jobs::mutex.lock();
			::jobs::finished.emplace_back( std::move( finished ) );
			::jobs::mutex.unlock();
		} else if ( callback != "" && type == "load" && payload.object.uid ) {
			// none: its entity is told (an add-on's model with the add-on off: what waits on its load counts it)
			auto failed = job;
			failed.failed = true;
			::jobs::mutex.lock();
			::jobs::finished.emplace_back( std::move( failed ) );
			::jobs::mutex.unlock();
		}
	});

	limen::thread::execute( tasks );
}

void limen::asset::processIO() {
	STATIC_THREAD_LOCAL(limen::asset::Read::container_t, pendingReads);
	STATIC_THREAD_LOCAL(limen::asset::Stream::container_t, pendingStreams);

	::io_read::mutex.lock();
	std::swap(pendingReads, ::io_read::queue);
	::io_read::mutex.unlock();
	::io_stream::mutex.lock();
	std::swap(pendingStreams, ::io_stream::queue);
	::io_stream::mutex.unlock();

	if ( pendingReads.empty() && pendingStreams.empty() ) return;

	limen::asset::processIO( pendingReads, pendingStreams, limen::asset::asyncQueue, false );	
}
void limen::asset::processIO( const limen::asset::Read::container_t& pendingReads, bool async, bool wait ) {
	return limen::asset::processIO( pendingReads, {}, async, wait );
}
void limen::asset::processIO( const limen::asset::Stream::container_t& pendingStreams, bool async, bool wait ) {
	return limen::asset::processIO( {}, pendingStreams, async, wait );
}
void limen::asset::processIO( const limen::asset::Read::container_t& pendingReads, const limen::asset::Stream::container_t& pendingStreams, bool async, bool wait ) {
	// to-do: check if const char* overload works again
	auto tasks = limen::thread::schedule( limen::stl::string( async ? limen::thread::asyncThreadName : limen::thread::mainThreadName ), wait );
	if ( pendingReads.empty() && pendingStreams.empty() ) return;

	for ( auto& [filename, requests] : pendingReads ) {
		tasks.queue([filename, requests = std::move(requests)]() {
			limen::stl::vector<pod::ScatterRequest> scatters(requests.size());
			limen::stl::vector<limen::stl::vector<uint8_t>> localBuffers(requests.size());
			
			for ( auto i = 0; i < requests.size(); ++i ) {
				auto& req = requests[i];
				scatters[i] = { req.offset, req.length, req.dest };
				
				if ( !req.dest && req.length > 0 ) {
					localBuffers[i].resize( req.length );
					scatters[i].dest = localBuffers[i].data();
				}
			}

			limen::io::readScatter( filename, scatters );

			for ( auto i = 0; i < requests.size(); ++i ) {
				auto& req = requests[i];
				if ( req.callback ) req.callback();
				else if ( req.callbackBuffered ) req.callbackBuffered( std::move( localBuffers[i] ) );
			}
		});
	}

	for (auto& [filename, requests] : pendingStreams) {
		tasks.queue([filename = filename, requests = std::move(requests)]() mutable {
			size_t maxEndOffset = 0;
			for ( auto& req : requests ) {
				maxEndOffset = std::max(maxEndOffset, req.offset + req.length);
			}

			size_t readChunkSize = ext::zlib::bufferSize;
			for ( auto& req : requests ) {
				if ( req.chunkSize > 0 ) readChunkSize = std::min(readChunkSize, req.chunkSize);
			}

			size_t currentOffset = 0;
			limen::vfs::stream( filename, readChunkSize, [&](const uint8_t* data, size_t size) -> bool {
				size_t chunkStart = currentOffset;
				size_t chunkEnd = currentOffset + size;
				currentOffset += size;

				bool anyActive = false;
				for ( auto& req : requests ) {
					if ( !req.callback ) continue;
					anyActive = true;

					if ( chunkEnd > req.offset && chunkStart < req.offset + req.length ) {
						size_t copyStart = (chunkStart < req.offset) ? (req.offset - chunkStart) : 0;
						size_t copyLen = std::min(size - copyStart, (req.offset + req.length) - (chunkStart + copyStart));

						size_t absoluteFileOffset = chunkStart + copyStart;
						if ( !req.callback(data + copyStart, copyLen, absoluteFileOffset) ) req.callback = nullptr;
					}
					if ( chunkEnd >= req.offset + req.length ) req.callback = nullptr;
				}
				if ( chunkEnd >= maxEndOffset || !anyActive ) return false;

				return true;
			});
		});
	}

	limen::thread::execute(tasks);
}

void limen::asset::cache( const limen::asset::callback_t& callback, const limen::asset::Payload& payload ) {
	std::lock_guard<std::mutex> lock(::jobs::mutex);
	::jobs::queue.emplace_back(limen::asset::Job{ callback, "cache", payload });
}
void limen::asset::load( const limen::asset::callback_t& callback, const limen::asset::Payload& payload ) {
	std::lock_guard<std::mutex> lock(::jobs::mutex);
	::jobs::queue.emplace_back(limen::asset::Job{ callback, "load", payload });
}

void limen::asset::read( const limen::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback ) {
	std::lock_guard<std::mutex> lock(::io_read::mutex);
	limen::asset::read( ::io_read::queue, filename, offset, length, dest, callback );
}
void limen::asset::read( const limen::stl::string& filename, size_t offset, size_t length, std::function<void(limen::stl::vector<uint8_t>&&)> callback ) {
	std::lock_guard<std::mutex> lock(::io_read::mutex);
	limen::asset::read( ::io_read::queue, filename, offset, length, callback );
}

void limen::asset::stream( const limen::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback ) {
	std::lock_guard<std::mutex> lock(::io_stream::mutex);
	limen::asset::stream( ::io_stream::queue, filename, offset, length, chunkSize, callback );
}

void limen::asset::read( limen::asset::Read::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback ) {
	container[filename].emplace_back(limen::asset::Read{ offset, length, dest, callback });
}
void limen::asset::read( limen::asset::Read::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, std::function<void(limen::stl::vector<uint8_t>&&)> callback ) {
	container[filename].emplace_back(limen::asset::Read{ offset, length, nullptr, nullptr, callback });
}

void limen::asset::stream( limen::asset::Stream::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback ) {
	container[filename].emplace_back(limen::asset::Stream{ offset, length, chunkSize, callback });
}

// the loaders: by a file's name, else its extension
namespace {
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::asset::Loader>>& loaders() { // by key, the first is the primary kind
		static limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::asset::Loader>> map;
		return map;
	}
	const limen::stl::vector<limen::asset::Loader>* loadersOf( const limen::stl::string& filename ) {
		const limen::stl::string basename = limen::string::lowercase( limen::io::uncompressed( limen::io::filename( filename ) ) );
		if ( auto it = ::loaders().find( basename ); it != ::loaders().end() ) return &it->second;
		const limen::stl::string extension = limen::string::lowercase( limen::io::extension( filename, -1 ) );
		if ( auto it = ::loaders().find( extension ); it != ::loaders().end() ) return &it->second;
		return NULL;
	}
	limen::stl::vector<limen::stl::string>& loaderOrder() { // registration order: the first of a kind wins
		static limen::stl::vector<limen::stl::string> order;
		return order;
	}
	// a key's loader of a kind: the last registered (an addon's over the engine's)
	const limen::asset::Loader* activeOf( const limen::stl::vector<limen::asset::Loader>& list, TYPE_HASH_T kind ) {
		for ( auto it = list.rbegin(); it != list.rend(); ++it ) if ( it->kind == kind ) return &*it;
		return NULL;
	}
}
bool limen::asset::registerLoader( const limen::stl::vector<limen::stl::string>& keys, const limen::asset::Loader& loader ) {
	auto owned = loader;
	owned.owner = limen::init::current().id;
	for ( auto& key : keys ) {
		const auto k = limen::string::lowercase( key );
		if ( ::loaders().count( k ) == 0 ) ::loaderOrder().emplace_back( k );
		auto& list = ::loaders()[k];
		auto it = std::find_if( list.begin(), list.end(), [&]( const limen::asset::Loader& l ) { return l.kind == owned.kind && l.owner == owned.owner; } );
		if ( it != list.end() ) *it = owned; // the same kind again from the same one replaces it
		else list.emplace_back( owned );
	}
	return true;
}
bool limen::asset::unregisterLoader( const limen::stl::vector<limen::stl::string>& keys, TYPE_HASH_T kind ) {
	const uint64_t owner = limen::init::current().id;
	bool removed = false;
	for ( auto& key : keys ) {
		const auto k = limen::string::lowercase( key );
		auto it = ::loaders().find( k );
		if ( it == ::loaders().end() ) continue;
		auto& list = it->second;
		// the caller's own; else the last of the kind
		auto at = std::find_if( list.rbegin(), list.rend(), [&]( const limen::asset::Loader& l ){ return l.kind == kind && l.owner == owner; } );
		if ( at == list.rend() ) at = std::find_if( list.rbegin(), list.rend(), [&]( const limen::asset::Loader& l ){ return l.kind == kind; } );
		if ( at != list.rend() ) { list.erase( std::next( at ).base() ); removed = true; }
		if ( list.empty() ) {
			::loaders().erase( it );
			auto& order = ::loaderOrder();
			order.erase( std::remove( order.begin(), order.end(), k ), order.end() );
		}
	}
	return removed;
}
const limen::asset::Loader* limen::asset::loaderOf( const limen::stl::string& filename ) {
	const auto* list = ::loadersOf( filename );
	return list && !list->empty() ? ::activeOf( *list, list->front().kind ) : NULL;
}
const limen::asset::Loader* limen::asset::loaderOf( const limen::stl::string& filename, TYPE_HASH_T kind ) {
	const auto* list = ::loadersOf( filename );
	return list ? ::activeOf( *list, kind ) : NULL;
}
bool limen::asset::exists( const limen::stl::string& filename ) { return limen::io::exists( filename ); }
const limen::asset::Loader* limen::asset::loaderOf( limen::asset::Type type ) {
	if ( type == limen::asset::Type::UNKNOWN ) return NULL;
	for ( auto& key : ::loaderOrder() ) for ( auto& loader : ::loaders()[key] ) if ( loader.type == type ) return ::activeOf( ::loaders()[key], loader.kind );
	return NULL;
}

namespace {
	// where what the Dreamcast reads of a file goes, and whether one is there already that is not older than it
	limen::stl::string convertedOf( const limen::stl::string& filename, const limen::stl::string& target ) {
	#if !LIMEN_CONVERSION_TO_CACHE
		limen::stl::string output = limen::io::replace_extension( filename, target );
		if ( !limen::vfs::isPhysical( filename ) ) output = "cache://" + output;
		return output;
	#else
		return "cache://" + limen::io::replace_extension( filename, target );
	#endif
	}
	bool converted( const limen::stl::string& filename, const limen::stl::string& output ) {
		return limen::io::exists( output ) && limen::io::mtime( filename ) <= limen::io::mtime( output );
	}
	// a loaded image in the Dreamcast's format, ext::texconv::dreamcast
	bool convertImage( pod::Image& image, const limen::stl::string& filename ) {
	#if LIMEN_USE_DC_TEXCONV
		const auto output = ::convertedOf( filename, "dtex" );
		if ( limen::string::lowercase( limen::io::extension( filename, -1 ) ) == "dtex" || ::converted( filename, output ) ) return true;
		LIMEN_MSG_DEBUG_IN(Asset, "Converting image: {} => {}", filename, output );
		const auto bytes = limen::asset::dreamcastOf( image, filename );
		return !bytes.empty() && limen::io::write( output, bytes.data(), bytes.size() ) == bytes.size();
	#else
		return false;
	#endif
	}
	bool convertAudio( const limen::stl::string& filename ) {
	#if LIMEN_USE_ADP_ENCODER
		const auto output = ::convertedOf( filename, "adp" );
		if ( limen::string::lowercase( limen::io::extension( filename, -1 ) ) == "adp" || ::converted( filename, output ) ) return true;
		const auto encoded = limen::asset::dreamcastOf( filename );
		if ( encoded.empty() ) return false;
		LIMEN_MSG_DEBUG_IN(Asset, "Converting audio: {} => {}", filename, output);
		return limen::io::write( output, encoded.data(), encoded.size() ) == encoded.size();
	#else
		return false;
	#endif
	}
}
limen::stl::vector<uint8_t> limen::asset::dreamcastOf( const pod::Image& image, const limen::stl::string& name ) {
	limen::stl::vector<uint8_t> bytes;
#if LIMEN_USE_DC_TEXCONV
	ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, limen::io::filename( name ) ) ), bytes );
#endif
	return bytes;
}
limen::stl::vector<uint8_t> limen::asset::dreamcastOf( const limen::stl::string& sound ) {
#if LIMEN_USE_ADP_ENCODER
	pod::PCM pcm; // (the AICA's ADPCM)
	if ( limen::audio::decode( sound, pcm ) ) return limen::audio::encode( "adp", pcm );
#endif
	return {};
}
bool limen::asset::convert( const pod::Image& image, const limen::stl::string& name, const limen::stl::string& source ) {
#if LIMEN_USE_DC_TEXCONV
	const auto output = ::convertedOf( name, "dtex" );
	if ( limen::io::exists( output ) && limen::io::mtime( source ) <= limen::io::mtime( output ) ) return true;
	LIMEN_MSG_DEBUG_IN(Asset, "Converting image: {} => {}", name, output );
	const auto bytes = limen::asset::dreamcastOf( image, name );
	return !bytes.empty() && limen::io::write( output, bytes.data(), bytes.size() ) == bytes.size();
#else
	return false;
#endif
}
bool limen::asset::convert( const limen::stl::string& filename ) {
	const auto* loader = limen::asset::loaderOf( filename );
	if ( !loader ) return false;
	if ( loader->type == limen::asset::Type::AUDIO ) return ::convertAudio( filename );
	if ( loader->type != limen::asset::Type::IMAGE ) return false;
#if LIMEN_USE_DC_TEXCONV
	if ( ::converted( filename, ::convertedOf( filename, "dtex" ) ) ) return true;
	pod::Image image;
	return limen::image::open( image, filename ) && ::convertImage( image, filename );
#else
	return false;
#endif
}
size_t limen::asset::convertAll( const limen::stl::string& folder ) {
	limen::stl::string prefix, relative;
	limen::io::splitUri( folder, prefix, relative );
	limen::stl::vector<limen::stl::string> seen;
	size_t converted = 0;
	for ( const auto& file : limen::vfs::list( folder, "", true ) ) {
		const auto path = prefix + file;
		if ( std::find( seen.begin(), seen.end(), path ) != seen.end() ) continue;
		seen.emplace_back( path );
		if ( limen::asset::convert( path ) ) ++converted;
	}
	return converted;
}

// the core loaders: images, sounds, data, scripts; graphs register through limen::graph::registerReader
static limen::init::Registration assetCoreLoaders( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "jpg", "jpeg", "png", "dtex" }, []( pod::Image& asset, limen::asset::Payload& payload ) {
		const limen::stl::string& filename = payload.filename;
		[[maybe_unused]] const limen::stl::string extension = limen::string::lowercase( limen::io::extension( filename, -1 ) );
		limen::image::open( asset, filename );
	#if LIMEN_IMPLICIT_CACHE
		::convertImage( asset, filename );
	#endif
		return true;
	} );
	limen::asset::registerLoader<limen::audio::Clip>( limen::asset::Type::AUDIO, { "ogg", "wav", "mp3", "adp" }, []( limen::audio::Clip& asset, limen::asset::Payload& payload ) {
		const limen::stl::string& filename = payload.filename;
		[[maybe_unused]] const limen::stl::string extension = limen::string::lowercase( limen::io::extension( filename, -1 ) );
		if ( payload.audio.streamed >= 0 ) asset.streamed = payload.audio.streamed > 0;
		limen::audio::load(asset, filename);
	#if LIMEN_IMPLICIT_CACHE
		::convertAudio( filename );
	#endif
		return true;
	} );
	limen::asset::registerLoader<ext::json::Value>( limen::asset::Type::JSON, { "json", "bson", "cbor", "msgpack", "ubjson", "bjdata", "toml" }, []( ext::json::Value& asset, limen::asset::Payload& payload ) {
		ext::json::read( payload.filename, asset );
		return true;
	} );
#if LIMEN_USE_LUA
	limen::asset::registerLoader<ext::lua::Script>( limen::asset::Type::LUA, { "lua" }, []( ext::lua::Script& asset, limen::asset::Payload& payload ) {
		// its environment is built where it runs: the Lua state is the main thread's, this may be the async thread
		asset.file = payload.filename;
		return true;
	} );
#endif
} );

namespace {
	// the importers' formats, whether or not this build has the importer (the Dreamcast reads none of them: their exports instead)
	constexpr const char* IMPORTED[] = { "glb", "gltf", "bsp", "mdl", "mis" };
	bool isGraph( const limen::stl::string& uri ) {
		const auto* loader = limen::asset::loaderOf( uri );
		const auto extension = limen::string::lowercase( limen::io::extension( uri, -1 ) );
		if ( std::find( std::begin( IMPORTED ), std::end( IMPORTED ), extension ) != std::end( IMPORTED ) ) return true;
		return ( loader && loader->type == limen::asset::Type::GRAPH ) || extension == LIMEN_PACK_EXTENSION || limen::io::filename( uri ).starts_with( "graph." );
	}
}
limen::stl::string limen::asset::exportBase( const limen::stl::string& source ) {
	auto base = limen::io::normalize( source );
	const auto slash = base.find_last_of( '/' );
	if ( limen::io::filename( base ).starts_with( "graph." ) ) base.resize( slash ); // an unpacked export
	else if ( const auto dot = base.find_last_of( '.' ); dot != limen::stl::string::npos && ( slash == limen::stl::string::npos || dot > slash ) ) base.resize( dot );
	if ( limen::string::lowercase( base ).ends_with( LIMEN_PACK_SUFFIX ) ) base.resize( base.size() - LIMEN_PACK_SUFFIX_SIZE ); // inside a pack: the pack
	return base;
}
namespace {
	// where `source`'s export is laid out, as a model's (`graph`) or a file's
	limen::stl::string layoutAs( const limen::stl::string& source, bool packed, bool graph ) {
		const auto base = graph ? limen::asset::exportBase( source ) : limen::io::normalize( source );
		auto layout = limen::vfs::layoutOf( base );
		if ( layout.empty() ) {
			limen::stl::string prefix, relative;
			limen::io::splitUri( base, prefix, relative );
			while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
			if ( relative.starts_with( "sound/" ) ) relative = "sounds/" + relative.substr( 6 ); // Source's folder name
			layout = relative;
			if ( limen::vfs::uriOf( relative ).starts_with( "data://" ) ) layout = "scenes/" + relative;
		}
		if ( !graph ) return layout;
		return packed ? layout + LIMEN_PACK_SUFFIX : layout + "/graph.json";
	}
}
limen::stl::string limen::asset::exportLayoutOf( const limen::stl::string& source, bool packed ) {
	return source.empty() ? "" : ::layoutAs( source, packed, ::isGraph( source ) );
}
limen::stl::string limen::asset::exportOf( const limen::stl::string& source, bool packed ) {
	if ( source.empty() ) return "";
	// under data/: beside it, by its own scheme
	if ( !limen::vfs::layoutOf( source ).empty() ) return !::isGraph( source ) ? source : limen::asset::exportBase( source ) + ( packed ? LIMEN_PACK_SUFFIX : "/graph.json" );
	return limen::vfs::uriOf( limen::asset::exportLayoutOf( source, packed ) );
}
limen::stl::string limen::asset::readable( const limen::stl::string& uri ) {
	const auto extension = limen::string::lowercase( limen::io::extension( uri, -1 ) );
	if ( extension == LIMEN_PACK_EXTENSION || limen::io::filename( uri ).starts_with( "graph." ) || uri.find( '#' ) != limen::stl::string::npos ) return uri; // a pack, an export or a part of a file: as named
	const auto* loader = limen::asset::loaderOf( uri );
	const bool graph = loader && loader->type == limen::asset::Type::GRAPH;
	if ( loader && !graph && !limen::vfs::layoutOf( uri ).empty() ) return uri; // a data/ file this build reads is its own export
	limen::stl::string exported;
	int over = INT_MIN;
	for ( const bool packed : { true, false } ) {
		const auto candidate = limen::asset::exportOf( uri, packed );
		const int priority = candidate.empty() ? INT_MIN : limen::vfs::priorityOf( candidate );
		if ( priority > over ) { exported = candidate; over = priority; }
		if ( loader && !graph ) break;
	}
	// an image nothing here reads (an add-on's format, the add-on off), exported as the engine's own (limen::editor export)
	if ( !loader ) if ( const auto png = limen::asset::pictureExportOf( uri ); limen::vfs::priorityOf( png ) != INT_MIN ) return png;
	// a model nothing here reads nor knows by its extension (a Dark object's .bin, the add-on off): its export as a model's, if one is there
	if ( !loader && exported.empty() && !::isGraph( uri ) && limen::vfs::layoutOf( uri ).empty() ) for ( const bool packed : { true, false } ) {
		const auto candidate = limen::vfs::uriOf( ::layoutAs( uri, packed, true ) );
		if ( const int priority = limen::vfs::priorityOf( candidate ); priority > over ) { exported = candidate; over = priority; }
	}
	if ( exported.empty() ) return uri;
	// what this build has no reader for (a glTF, a map on the Dreamcast) is its export
	return loader && limen::vfs::priorityOf( uri ) >= over ? uri : exported;
}
limen::stl::string limen::asset::pictureExportOf( const limen::stl::string& uri, bool layout ) {
	const size_t hash = uri.find( '#' );
	const limen::stl::string file = hash == limen::stl::string::npos ? uri : uri.substr( 0, hash );
	limen::stl::string part;
	if ( hash != limen::stl::string::npos ) {
		part = ".";
		for ( const char c : uri.substr( hash + 1 ) ) part += std::isalnum( (unsigned char) c ) || c == '-' || c == '_' ? c : '_';
	}
	return ( layout ? limen::asset::exportLayoutOf( file ) : limen::asset::exportOf( file, false ) ) + part + ".png";
}
limen::stl::vector<uint8_t> limen::asset::pictureOf( const pod::Image& image ) {
	limen::stl::vector<uint8_t> png;
	limen::image::save( image, png, true, "png" ); // (the core image loader opens it flipped)
	return png;
}
limen::asset::Payload limen::asset::resolvePart( const limen::stl::string& uri ) {
	const size_t hash = uri.find( '#' );
	if ( hash == limen::stl::string::npos ) return limen::asset::resolveToPayload( uri );
	const limen::stl::string file = uri.substr( 0, hash );
	if ( !limen::asset::loaderOf( file ) ) if ( const auto png = limen::asset::pictureExportOf( uri ); limen::vfs::priorityOf( png ) != INT_MIN ) return limen::asset::resolveToPayload( png );
	auto payload = limen::asset::resolveToPayload( file );
	payload.selector = uri.substr( hash + 1 );
	return payload;
}
limen::asset::Payload limen::asset::resolveToPayload( const limen::stl::string& _uri, const limen::stl::string& mime ) {
	const auto uri = limen::asset::readable( _uri );
	// a pack loads its manifest's root, a graph or a prefab
	if ( limen::string::lowercase( limen::io::extension( uri, -1 ) ) == LIMEN_PACK_EXTENSION ) {
		const auto root = limen::pack::rootOf( uri );
		if ( !root.empty() ) return limen::asset::resolveToPayload( root, mime );
	}
	limen::asset::Payload payload;
	payload.filename = uri;
	payload.uri = uri;
	payload.mime = mime;

	if ( const auto* loader = limen::asset::loaderOf( uri ) ) payload.type = loader->type;

	return payload;
}

const limen::property::Table& limen::asset::Payload::properties() {
	using Self = limen::asset::Payload;
	static const auto table = limen::property::table<Self>( "asset", {
		LIMEN_PROPERTY( type, "type", "what it is read as" ).named( { { "unknown", UNKNOWN }, { "image", IMAGE }, { "audio", AUDIO }, { "lua", LUA }, { "json", JSON }, { "graph", GRAPH } } ),
		LIMEN_PROPERTY( filename, "filename", "the file read" ),
		LIMEN_PROPERTY( uri, "uri", "the name it was asked by" ),
		LIMEN_PROPERTY( mime, "mime", "its mime type" ),
		LIMEN_PROPERTY( object, "object", "the entity it is for" ),
	} );
	return table;
}

bool limen::asset::isExpected( const limen::asset::Payload& payload, limen::asset::Type expected ) {
	if ( payload.filename == "" ) return false;
	if ( payload.type != expected ) return false;
	return true;
}

limen::stl::string limen::asset::cache( limen::asset::Payload& payload ) {
	limen::stl::string filename = payload.filename;
	limen::stl::string extension = limen::io::extension( filename );

	if ( !limen::io::exists( filename ) ) {
		if ( !limen::asset::assertionLoad ) {
			LIMEN_MSG_ERROR("Failed to preload {}, does not exist", filename);
		} else {
			LIMEN_EXCEPTION("Failed to preload {}, does not exist", filename);
		}
		return "";
	}
	limen::stl::string actual = payload.hash;
	if ( payload.hash != "" && (actual = limen::io::hash( filename )) != payload.hash ) {
		if ( !limen::asset::assertionLoad ) {
			LIMEN_MSG_ERROR("Failed to preload {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		} else {
			LIMEN_EXCEPTION("Failed to preload {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		}
		return "";
	}
#if LIMEN_ENV_DREAMCAST
	LIMEN_MSG_DEBUG_IN(Asset, "Preloading {}", filename);
//	DC_STATS();
#endif
	return payload.filename = filename;
}
limen::stl::string limen::asset::load( limen::asset::Payload& payload ) {
	limen::stl::string filename = payload.filename;
	limen::stl::string extension = limen::string::lowercase(limen::io::extension( payload.filename, -1 ));
	limen::stl::string basename = limen::string::lowercase( limen::io::uncompressed( limen::io::filename( payload.filename ) ) );

	if ( !limen::io::exists( filename ) ) {
		if ( !limen::asset::assertionLoad ) {
			LIMEN_MSG_ERROR("Failed to load {}: does not exist", filename);
		} else {
			LIMEN_EXCEPTION("Failed to load {}: does not exist", filename);
		}
		return "";
	}
	limen::stl::string actual = payload.hash;
	if ( payload.hash != "" && (actual = limen::io::hash( filename )) != payload.hash ) {
		if ( !limen::asset::assertionLoad ) {
			LIMEN_MSG_ERROR("Failed to load {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		} else {
			LIMEN_EXCEPTION("Failed to load {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		}
		return "";
	}

#if LIMEN_ENV_DREAMCAST
	LIMEN_MSG_DEBUG_IN(Asset, "Loading {}", filename);
//	DC_STATS();
#endif

	if ( payload.asComponent && payload.object.uid && !limen::Entity::find( payload.object.uid ) ) {
		LIMEN_MSG_DEBUG_IN(Asset, "Dropping {}: its entity ({}) is gone", filename, payload.object.uid);
		return "";
	}

	// the loader by name or extension, else the first of the payload's declared type
	const auto* loader = limen::asset::loaderOf( filename );
	if ( !loader || ( payload.type != limen::asset::Type::UNKNOWN && loader->type != payload.type ) ) loader = limen::asset::loaderOf( payload.type );
	if ( !loader ) { LIMEN_MSG_ERROR("Failed to parse {}: unimplemented extension: {}", filename, extension ); }
	else loader->load( payload );

#if LIMEN_ENV_DREAMCAST
	LIMEN_MSG_DEBUG_IN(Asset, "Loaded {}", filename);
//	DC_STATS();
#endif

	return payload.filename = filename;
}
bool limen::asset::has( const limen::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
	return limen::asset::map.count( url ) > 0;
}
bool limen::asset::has( const limen::asset::Payload& payload ) {
	if ( payload.asComponent ) return true;
	return limen::asset::has( payload.filename );
}
void limen::asset::remove( const limen::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
	if ( !limen::asset::has( url ) ) return;
	auto userdata = std::move(limen::asset::map[url]);
	if ( userdata.data ) limen::userdata::destroy( userdata );
	limen::asset::map.erase( url );
}
limen::asset::userdata_t& limen::asset::get( const limen::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
	return limen::asset::map[url];
}
limen::asset::userdata_t limen::asset::release( const limen::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
	auto userdata = std::move(limen::asset::get( url ));
	limen::asset::map.erase( url );
	return userdata;
}
/*
limen::stl::string limen::asset::getOriginal( const limen::stl::string& uri ) {
	return uri;
	limen::stl::string extension = limen::io::extension( uri );
	auto& map = limen::asset::map; //getComponent<ext::json::Value>();
	if ( ext::json::isNull( map[extension][uri]["index"] ) ) return uri;
	std::size_t index = map[extension][uri]["index"].as<size_t>();

	limen::stl::string key = uri;
	ext::json::forEach( map[extension], [&]( const limen::stl::string& k, ext::json::Value& v ) {
		std::size_t i = v["index"].as<size_t>();
		if ( index == i && key != uri ) key = k;
	});
	return key;
}
*/