#include <uf/engine/asset/pack.h>
#include <uf/engine/asset/asset.h>
#include <climits>
#include <functional>
#include <iomanip>
#include <sys/stat.h>
#include <fstream>

#include <uf/utils/image/image.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/string/io.h>
#include <uf/utils/string/hash.h>
#include <uf/utils/thread/thread.h>
#include <uf/engine/property/property.h>
#include <uf/ext/lua/lua.h>
#include <uf/ext/zlib/zlib.h>
#include <uf/ext/texconv/texconv.h>

#include <mutex>

namespace {
	bool retrieve( const uf::stl::string& url, const uf::stl::string& filename, const uf::stl::string& hash = "" ) {
		uf::Http http = uf::http::get( url );
		if ( http.code < 200 || http.code > 300 ) {
			UF_MSG_ERROR("HTTP Error {} on GET {}", http.code, url);
			return false;
		}

		uf::stl::string actual = hash;
		if ( hash != "" && (actual = uf::string::sha256(url)) != hash ) {
			UF_MSG_ERROR("HTTP hash mismatch on GET {}: expected {}, got {}", url, hash, actual);
			return false;
		}

		uf::io::write( "./" + filename, http.response );
		return true;
	}

	namespace jobs {
		std::mutex mutex;
		uf::asset::Job::container_t queue;
		uf::asset::Job::container_t finished;
	};

	namespace io_read {
		std::mutex mutex;
		uf::asset::Read::container_t queue;
		uf::asset::Read::container_t finished;
	};

	namespace io_stream {
		std::mutex mutex;
		uf::asset::Stream::container_t queue;
		uf::asset::Stream::container_t finished;
	};
}

// uf::asset uf::asset::masterAssetLoader;
bool uf::asset::assertionLoad = true;
bool uf::asset::asyncQueue = true;
bool uf::asset::deferQueues = false;
uf::stl::unordered_map<uf::stl::string, uf::asset::userdata_t> uf::asset::map;
std::recursive_mutex uf::asset::mutex;
uf::Serializer uf::asset::metadata;

void uf::asset::processQueue() {
	STATIC_THREAD_LOCAL(uf::asset::Job::container_t, jobs);
	uf::asset::Job::container_t finishedJobs;

	::jobs::mutex.lock();
	std::swap( jobs, ::jobs::queue );
	std::swap( finishedJobs, ::jobs::finished );
	::jobs::mutex.unlock();
	
	if ( jobs.empty() && finishedJobs.empty() ) return;

	// callbacks are the requesters' hooks, run here on the main thread in the scene's tick, never the async thread
	for ( auto& job : finishedJobs ) uf::hook::call( job.callback, job.payload );

	// to-do: check if const char* overload works again
	auto tasks = uf::thread::schedule( uf::stl::string( uf::asset::asyncQueue ? uf::thread::asyncThreadName : uf::thread::mainThreadName ), false );
	for ( auto& job : jobs ) tasks.queue([=]{
		auto callback = job.callback;
		auto type = job.type;
		auto payload = job.payload;

		if ( payload.filename == "" || callback == "" ) return;

		uf::stl::string filename = type == "cache" ? uf::asset::cache(payload) : uf::asset::load(payload);

		if ( callback != "" && filename != "" ) {
			auto finished = job;
			finished.payload.product = std::move( payload.product ); // the loader's result, handed to the main thread
			::jobs::mutex.lock();
			::jobs::finished.emplace_back( std::move( finished ) );
			::jobs::mutex.unlock();
		}
	});

	uf::thread::execute( tasks );
}

void uf::asset::processIO() {
	STATIC_THREAD_LOCAL(uf::asset::Read::container_t, pendingReads);
	STATIC_THREAD_LOCAL(uf::asset::Stream::container_t, pendingStreams);

	::io_read::mutex.lock();
	std::swap(pendingReads, ::io_read::queue);
	::io_read::mutex.unlock();
	::io_stream::mutex.lock();
	std::swap(pendingStreams, ::io_stream::queue);
	::io_stream::mutex.unlock();

	if ( pendingReads.empty() && pendingStreams.empty() ) return;

	uf::asset::processIO( pendingReads, pendingStreams, uf::asset::asyncQueue, false );	
}
void uf::asset::processIO( const uf::asset::Read::container_t& pendingReads, bool async, bool wait ) {
	return uf::asset::processIO( pendingReads, {}, async, wait );
}
void uf::asset::processIO( const uf::asset::Stream::container_t& pendingStreams, bool async, bool wait ) {
	return uf::asset::processIO( {}, pendingStreams, async, wait );
}
void uf::asset::processIO( const uf::asset::Read::container_t& pendingReads, const uf::asset::Stream::container_t& pendingStreams, bool async, bool wait ) {
	// to-do: check if const char* overload works again
	auto tasks = uf::thread::schedule( uf::stl::string( async ? uf::thread::asyncThreadName : uf::thread::mainThreadName ), wait );
	if ( pendingReads.empty() && pendingStreams.empty() ) return;

	for ( auto& [filename, requests] : pendingReads ) {
		tasks.queue([filename, requests = std::move(requests)]() {
			uf::stl::vector<pod::ScatterRequest> scatters(requests.size());
			uf::stl::vector<uf::stl::vector<uint8_t>> localBuffers(requests.size());
			
			for ( auto i = 0; i < requests.size(); ++i ) {
				auto& req = requests[i];
				scatters[i] = { req.offset, req.length, req.dest };
				
				if ( !req.dest && req.length > 0 ) {
					localBuffers[i].resize( req.length );
					scatters[i].dest = localBuffers[i].data();
				}
			}

			uf::io::readScatter( filename, scatters );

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
			uf::vfs::stream( filename, readChunkSize, [&](const uint8_t* data, size_t size) -> bool {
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

	uf::thread::execute(tasks);
}

void uf::asset::cache( const uf::asset::callback_t& callback, const uf::asset::Payload& payload ) {
	std::lock_guard<std::mutex> lock(::jobs::mutex);
	::jobs::queue.emplace_back(uf::asset::Job{ callback, "cache", payload });
}
void uf::asset::load( const uf::asset::callback_t& callback, const uf::asset::Payload& payload ) {
	std::lock_guard<std::mutex> lock(::jobs::mutex);
	::jobs::queue.emplace_back(uf::asset::Job{ callback, "load", payload });
}

void uf::asset::read( const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback ) {
	std::lock_guard<std::mutex> lock(::io_read::mutex);
	uf::asset::read( ::io_read::queue, filename, offset, length, dest, callback );
}
void uf::asset::read( const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback ) {
	std::lock_guard<std::mutex> lock(::io_read::mutex);
	uf::asset::read( ::io_read::queue, filename, offset, length, callback );
}

void uf::asset::stream( const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback ) {
	std::lock_guard<std::mutex> lock(::io_stream::mutex);
	uf::asset::stream( ::io_stream::queue, filename, offset, length, chunkSize, callback );
}

void uf::asset::read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback ) {
	container[filename].emplace_back(uf::asset::Read{ offset, length, dest, callback });
}
void uf::asset::read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback ) {
	container[filename].emplace_back(uf::asset::Read{ offset, length, nullptr, nullptr, callback });
}

void uf::asset::stream( uf::asset::Stream::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback ) {
	container[filename].emplace_back(uf::asset::Stream{ offset, length, chunkSize, callback });
}

// the loaders: by a file's name, else its extension
namespace {
	uf::stl::unordered_map<uf::stl::string, uf::stl::vector<uf::asset::Loader>>& loaders() { // by key, the first is the primary kind
		static uf::stl::unordered_map<uf::stl::string, uf::stl::vector<uf::asset::Loader>> map;
		return map;
	}
	const uf::stl::vector<uf::asset::Loader>* loadersOf( const uf::stl::string& filename ) {
		const uf::stl::string basename = uf::string::lowercase( uf::io::uncompressed( uf::io::filename( filename ) ) );
		if ( auto it = ::loaders().find( basename ); it != ::loaders().end() ) return &it->second;
		const uf::stl::string extension = uf::string::lowercase( uf::io::extension( filename, -1 ) );
		if ( auto it = ::loaders().find( extension ); it != ::loaders().end() ) return &it->second;
		return NULL;
	}
	uf::stl::vector<uf::stl::string>& loaderOrder() { // registration order: the first of a kind wins
		static uf::stl::vector<uf::stl::string> order;
		return order;
	}
}
bool uf::asset::registerLoader( const uf::stl::vector<uf::stl::string>& keys, const uf::asset::Loader& loader ) {
	for ( auto& key : keys ) {
		const auto k = uf::string::lowercase( key );
		if ( ::loaders().count( k ) == 0 ) ::loaderOrder().emplace_back( k );
		auto& list = ::loaders()[k];
		auto it = std::find_if( list.begin(), list.end(), [&]( const uf::asset::Loader& l ) { return l.kind == loader.kind; } );
		if ( it != list.end() ) *it = loader; // the same kind again replaces it
		else list.emplace_back( loader );
	}
	return true;
}
const uf::asset::Loader* uf::asset::loaderOf( const uf::stl::string& filename ) {
	const auto* list = ::loadersOf( filename );
	return list && !list->empty() ? &list->front() : NULL;
}
const uf::asset::Loader* uf::asset::loaderOf( const uf::stl::string& filename, TYPE_HASH_T kind ) {
	if ( const auto* list = ::loadersOf( filename ) ) for ( auto& loader : *list ) if ( loader.kind == kind ) return &loader;
	return NULL;
}
bool uf::asset::exists( const uf::stl::string& filename ) { return uf::io::exists( filename ); }
const uf::asset::Loader* uf::asset::loaderOf( uf::asset::Type type ) {
	if ( type == uf::asset::Type::UNKNOWN ) return NULL;
	for ( auto& key : ::loaderOrder() ) for ( auto& loader : ::loaders()[key] ) if ( loader.type == type ) return &loader;
	return NULL;
}

namespace {
	// where what the Dreamcast reads of a file goes, and whether one is there already that is not older than it
	uf::stl::string convertedOf( const uf::stl::string& filename, const uf::stl::string& target ) {
	#if !UF_CONVERSION_TO_CACHE
		uf::stl::string output = uf::io::replace_extension( filename, target );
		if ( !uf::vfs::isPhysical( filename ) ) output = "cache://" + output;
		return output;
	#else
		return "cache://" + uf::io::replace_extension( filename, target );
	#endif
	}
	bool converted( const uf::stl::string& filename, const uf::stl::string& output ) {
		return uf::io::exists( output ) && uf::io::mtime( filename ) <= uf::io::mtime( output );
	}
	// a loaded image in the Dreamcast's format, ext::texconv::dreamcast
	bool convertImage( pod::Image& image, const uf::stl::string& filename ) {
	#if UF_USE_DC_TEXCONV
		const auto output = ::convertedOf( filename, "dtex" );
		if ( uf::string::lowercase( uf::io::extension( filename, -1 ) ) == "dtex" || ::converted( filename, output ) ) return true;
		UF_MSG_DEBUG_IN(Asset, "Converting image: {} => {}", filename, output );
		ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, uf::io::filename( filename ) ) ), output );
		return true;
	#else
		return false;
	#endif
	}
	// a sound as the AICA's ADPCM
	bool convertAudio( const uf::stl::string& filename ) {
	#if UF_USE_ADP_ENCODER
		const auto output = ::convertedOf( filename, "adp" );
		if ( uf::string::lowercase( uf::io::extension( filename, -1 ) ) == "adp" || ::converted( filename, output ) ) return true;
		pod::PCM pcm;
		if ( !uf::audio::decode( filename, pcm ) ) return false;
		const auto encoded = uf::audio::encode( "adp", pcm );
		if ( encoded.empty() ) return false;
		UF_MSG_DEBUG_IN(Asset, "Converting audio: {} => {}", filename, output);
		return uf::io::write( output, encoded.data(), encoded.size() ) == encoded.size();
	#else
		return false;
	#endif
	}
}
bool uf::asset::convert( const pod::Image& image, const uf::stl::string& name, const uf::stl::string& source ) {
#if UF_USE_DC_TEXCONV
	const auto output = ::convertedOf( name, "dtex" );
	if ( uf::io::exists( output ) && uf::io::mtime( source ) <= uf::io::mtime( output ) ) return true;
	UF_MSG_DEBUG_IN(Asset, "Converting image: {} => {}", name, output );
	uf::stl::vector<uint8_t> bytes;
	ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, uf::io::filename( name ) ) ), bytes );
	return !bytes.empty() && uf::io::write( output, bytes.data(), bytes.size() ) == bytes.size();
#else
	return false;
#endif
}
bool uf::asset::convert( const uf::stl::string& filename ) {
	const auto* loader = uf::asset::loaderOf( filename );
	if ( !loader ) return false;
	if ( loader->type == uf::asset::Type::AUDIO ) return ::convertAudio( filename );
	if ( loader->type != uf::asset::Type::IMAGE ) return false;
#if UF_USE_DC_TEXCONV
	if ( ::converted( filename, ::convertedOf( filename, "dtex" ) ) ) return true;
	pod::Image image;
	return uf::image::open( image, filename ) && ::convertImage( image, filename );
#else
	return false;
#endif
}
size_t uf::asset::convertAll( const uf::stl::string& folder ) {
	uf::stl::string prefix, relative;
	uf::io::splitUri( folder, prefix, relative );
	uf::stl::vector<uf::stl::string> seen;
	size_t converted = 0;
	for ( const auto& file : uf::vfs::list( folder, "", true ) ) {
		const auto path = prefix + file;
		if ( std::find( seen.begin(), seen.end(), path ) != seen.end() ) continue;
		seen.emplace_back( path );
		if ( uf::asset::convert( path ) ) ++converted;
	}
	return converted;
}

// the core loaders: images, sounds, data, scripts; graphs register through uf::graph::registerReader
static uf::StaticInitialization assetCoreLoaders( []{
	uf::asset::registerLoader<pod::Image>( uf::asset::Type::IMAGE, { "jpg", "jpeg", "png", "dtex" }, []( pod::Image& asset, uf::asset::Payload& payload ) {
		const uf::stl::string& filename = payload.filename;
		[[maybe_unused]] const uf::stl::string extension = uf::string::lowercase( uf::io::extension( filename, -1 ) );
		uf::image::open( asset, filename );
		::convertImage( asset, filename );
		return true;
	} );
	uf::asset::registerLoader<pod::AudioClip>( uf::asset::Type::AUDIO, { "ogg", "wav", "adp" }, []( pod::AudioClip& asset, uf::asset::Payload& payload ) {
		const uf::stl::string& filename = payload.filename;
		[[maybe_unused]] const uf::stl::string extension = uf::string::lowercase( uf::io::extension( filename, -1 ) );
		if ( payload.audio.streamed >= 0 ) asset.streamed = payload.audio.streamed > 0;
		uf::audio::load(asset, filename);
		::convertAudio( filename );
		return true;
	} );
	uf::asset::registerLoader<uf::Serializer>( uf::asset::Type::JSON, { "json", "bson", "cbor", "msgpack", "ubjson", "bjdata", "toml" }, []( uf::Serializer& asset, uf::asset::Payload& payload ) {
		asset.readFromFile( payload.filename );
		return true;
	} );
#if UF_USE_LUA
	uf::asset::registerLoader<ext::lua::Script>( uf::asset::Type::LUA, { "lua" }, []( ext::lua::Script& asset, uf::asset::Payload& payload ) {
		// its environment is built where it runs: the Lua state is the main thread's, this may be the async thread
		asset.file = payload.filename;
		return true;
	} );
#endif
} );

namespace {
	// the importers' formats, whether or not this build has the importer (the Dreamcast reads none of them: their exports instead)
	constexpr const char* IMPORTED[] = { "glb", "gltf", "bsp", "mdl", "mis" };
	bool isGraph( const uf::stl::string& uri ) {
		const auto* loader = uf::asset::loaderOf( uri );
		const auto extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
		if ( std::find( std::begin( IMPORTED ), std::end( IMPORTED ), extension ) != std::end( IMPORTED ) ) return true;
		return ( loader && loader->type == uf::asset::Type::GRAPH ) || extension == "pack" || uf::io::filename( uri ).starts_with( "graph." );
	}
}
uf::stl::string uf::asset::exportBase( const uf::stl::string& source ) {
	auto base = uf::io::normalize( source );
	const auto slash = base.find_last_of( '/' );
	if ( uf::io::filename( base ).starts_with( "graph." ) ) base.resize( slash ); // an unpacked export
	else if ( const auto dot = base.find_last_of( '.' ); dot != uf::stl::string::npos && ( slash == uf::stl::string::npos || dot > slash ) ) base.resize( dot );
	if ( uf::string::lowercase( base ).ends_with( ".pack" ) ) base.resize( base.size() - 5 ); // inside a pack: the pack
	return base;
}
uf::stl::string uf::asset::exportLayoutOf( const uf::stl::string& source, bool packed ) {
	if ( source.empty() ) return "";
	const bool graph = ::isGraph( source );
	const auto base = graph ? uf::asset::exportBase( source ) : uf::io::normalize( source );
	auto layout = uf::vfs::layoutOf( base );
	if ( layout.empty() ) {
		uf::stl::string prefix, relative;
		uf::io::splitUri( base, prefix, relative );
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		if ( relative.starts_with( "sound/" ) ) relative = "sounds/" + relative.substr( 6 ); // Source's folder name
		layout = relative;
		if ( uf::vfs::uriOf( relative ).starts_with( "data://" ) ) layout = "scenes/" + relative;
	}
	if ( !graph ) return layout;
	return packed ? layout + ".pack" : layout + "/graph.json";
}
uf::stl::string uf::asset::exportOf( const uf::stl::string& source, bool packed ) {
	if ( source.empty() ) return "";
	// under data/: beside it, by its own scheme
	if ( !uf::vfs::layoutOf( source ).empty() ) return !::isGraph( source ) ? source : uf::asset::exportBase( source ) + ( packed ? ".pack" : "/graph.json" );
	return uf::vfs::uriOf( uf::asset::exportLayoutOf( source, packed ) );
}
uf::stl::string uf::asset::readable( const uf::stl::string& uri ) {
	const auto extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
	if ( extension == "pack" || uf::io::filename( uri ).starts_with( "graph." ) || uri.find( '#' ) != uf::stl::string::npos ) return uri; // a pack, an export or a part of a file: as named
	const auto* loader = uf::asset::loaderOf( uri );
	const bool graph = loader && loader->type == uf::asset::Type::GRAPH;
	if ( loader && !graph && !uf::vfs::layoutOf( uri ).empty() ) return uri; // a data/ file this build reads is its own export
	uf::stl::string exported;
	int over = INT_MIN;
	for ( const bool packed : { true, false } ) {
		const auto candidate = uf::asset::exportOf( uri, packed );
		const int priority = candidate.empty() ? INT_MIN : uf::vfs::priorityOf( candidate );
		if ( priority > over ) { exported = candidate; over = priority; }
		if ( loader && !graph ) break;
	}
	if ( exported.empty() ) return uri;
	// what this build has no reader for (a glTF, a map on the Dreamcast) is its export
	return loader && uf::vfs::priorityOf( uri ) >= over ? uri : exported;
}
uf::asset::Payload uf::asset::resolveToPayload( const uf::stl::string& _uri, const uf::stl::string& mime ) {
	const auto uri = uf::asset::readable( _uri );
	// a pack loads its manifest's root, a graph or a prefab
	if ( uf::string::lowercase( uf::io::extension( uri, -1 ) ) == "pack" ) {
		const auto root = uf::pack::rootOf( uri );
		if ( !root.empty() ) return uf::asset::resolveToPayload( root, mime );
	}
	uf::stl::string extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
	uf::stl::string basename = uf::string::lowercase( uf::io::uncompressed( uf::io::filename( uri ) ) );
	uf::asset::Payload payload;


	payload.filename = uri;
	payload.uri = uri;
	payload.mime = mime;

	if ( payload.filename.substr(0,5) != "https" && extension == "json" ) {
		payload.filename = uf::Serializer::resolveFilename( payload.filename );
	}

	if ( const auto* loader = uf::asset::loaderOf( uri ) ) payload.type = loader->type;

	return payload;
}

const uf::property::Table& uf::asset::Payload::properties() {
	using Self = uf::asset::Payload;
	static const auto table = uf::property::table<Self>( "asset", {
		UF_PROPERTY( type, "type", "what it is read as" ).named( { { "unknown", UNKNOWN }, { "image", IMAGE }, { "audio", AUDIO }, { "lua", LUA }, { "json", JSON }, { "graph", GRAPH } } ),
		UF_PROPERTY( filename, "filename", "the file read" ),
		UF_PROPERTY( uri, "uri", "the name it was asked by" ),
		UF_PROPERTY( mime, "mime", "its mime type" ),
		UF_PROPERTY( object, "object", "the entity it is for" ),
	} );
	return table;
}

bool uf::asset::isExpected( const uf::asset::Payload& payload, uf::asset::Type expected ) {
	if ( payload.filename == "" ) return false;
	if ( payload.type != expected ) return false;
	return true;
}

uf::stl::string uf::asset::cache( uf::asset::Payload& payload ) {
	uf::stl::string filename = payload.filename;
	uf::stl::string extension = uf::io::extension( filename );

	if ( !uf::io::exists( filename ) ) {
		if ( !uf::asset::assertionLoad ) {
			UF_MSG_ERROR("Failed to preload {}, does not exist", filename);
		} else {
			UF_EXCEPTION("Failed to preload {}, does not exist", filename);
		}
		return "";
	}
	uf::stl::string actual = payload.hash;
	if ( payload.hash != "" && (actual = uf::io::hash( filename )) != payload.hash ) {
		if ( !uf::asset::assertionLoad ) {
			UF_MSG_ERROR("Failed to preload {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		} else {
			UF_EXCEPTION("Failed to preload {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		}
		return "";
	}
#if UF_ENV_DREAMCAST
	UF_MSG_DEBUG_IN(Asset, "Preloading {}", filename);
//	DC_STATS();
#endif
	return payload.filename = filename;
}
uf::stl::string uf::asset::load( uf::asset::Payload& payload ) {
	uf::stl::string filename = payload.filename;
	uf::stl::string extension = uf::string::lowercase(uf::io::extension( payload.filename, -1 ));
	uf::stl::string basename = uf::string::lowercase( uf::io::uncompressed( uf::io::filename( payload.filename ) ) );

	if ( !uf::io::exists( filename ) ) {
		if ( !uf::asset::assertionLoad ) {
			UF_MSG_ERROR("Failed to load {}: does not exist", filename);
		} else {
			UF_EXCEPTION("Failed to load {}: does not exist", filename);
		}
		return "";
	}
	uf::stl::string actual = payload.hash;
	if ( payload.hash != "" && (actual = uf::io::hash( filename )) != payload.hash ) {
		if ( !uf::asset::assertionLoad ) {
			UF_MSG_ERROR("Failed to load {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		} else {
			UF_EXCEPTION("Failed to load {}: Hash mismatch; expected {}, got {}", filename, payload.hash, actual);
		}
		return "";
	}

#if UF_ENV_DREAMCAST
	UF_MSG_DEBUG_IN(Asset, "Loading {}", filename);
//	DC_STATS();
#endif

	if ( payload.asComponent && payload.object.uid && !uf::Entity::find( payload.object.uid ) ) {
		UF_MSG_DEBUG_IN(Asset, "Dropping {}: its entity ({}) is gone", filename, payload.object.uid);
		return "";
	}

	// the loader by name or extension, else the first of the payload's declared type
	const auto* loader = uf::asset::loaderOf( filename );
	if ( !loader || ( payload.type != uf::asset::Type::UNKNOWN && loader->type != payload.type ) ) loader = uf::asset::loaderOf( payload.type );
	if ( !loader ) { UF_MSG_ERROR("Failed to parse {}: unimplemented extension: {}", filename, extension ); }
	else loader->load( payload );

#if UF_ENV_DREAMCAST
	UF_MSG_DEBUG_IN(Asset, "Loaded {}", filename);
//	DC_STATS();
#endif

	return payload.filename = filename;
}
bool uf::asset::has( const uf::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
	return uf::asset::map.count( url ) > 0;
}
bool uf::asset::has( const uf::asset::Payload& payload ) {
	if ( payload.asComponent ) return true;
	return uf::asset::has( payload.filename );
}
void uf::asset::remove( const uf::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
	if ( !uf::asset::has( url ) ) return;
	auto userdata = std::move(uf::asset::map[url]);
	if ( userdata.data ) uf::userdata::destroy( userdata );
	uf::asset::map.erase( url );
}
uf::asset::userdata_t& uf::asset::get( const uf::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
	return uf::asset::map[url];
}
uf::asset::userdata_t uf::asset::release( const uf::stl::string& url ) {
	std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
	auto userdata = std::move(uf::asset::get( url ));
	uf::asset::map.erase( url );
	return userdata;
}
/*
uf::stl::string uf::asset::getOriginal( const uf::stl::string& uri ) {
	return uri;
	uf::stl::string extension = uf::io::extension( uri );
	auto& map = uf::asset::map; //getComponent<uf::Serializer>();
	if ( ext::json::isNull( map[extension][uri]["index"] ) ) return uri;
	std::size_t index = map[extension][uri]["index"].as<size_t>();

	uf::stl::string key = uri;
	ext::json::forEach( map[extension], [&]( const uf::stl::string& k, ext::json::Value& v ) {
		std::size_t i = v["index"].as<size_t>();
		if ( index == i && key != uri ) key = k;
	});
	return key;
}
*/