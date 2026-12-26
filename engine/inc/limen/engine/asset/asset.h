#pragma once

#include <limen/utils/http/http.h>
#include <limen/engine/entity/entity.h>
#include <limen/utils/resolvable/resolvable.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/image/image.h>
#include <functional>
#include <mutex>

#include "payload.h"

namespace limen {
	namespace asset {
		typedef limen::hook::name_t callback_t;
		struct Job {
			typedef limen::stl::vector<Job> container_t;

			limen::asset::callback_t callback = "";
			limen::stl::string type = "";
			limen::asset::Payload payload = {};
			bool failed = false; // it did not load: its entity hears asset:Failed.%UID% instead, so what waits on it does not wait on
		};
		struct Read {
			typedef limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Read>> container_t;

			size_t offset;
			size_t length;
			uint8_t* dest;
			std::function<void()> callback;
			std::function<void(limen::stl::vector<uint8_t>&&)> callbackBuffered;
		};
		struct Stream {
			typedef limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Stream>> container_t;

			size_t offset;
			size_t length;
			size_t chunkSize;
			std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback;
		};

		typedef pod::Userdata userdata_t;

		extern LIMEN_API bool assertionLoad;
		extern LIMEN_API bool asyncQueue;
		extern LIMEN_API bool deferQueues;
		
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, limen::asset::userdata_t> map;
		extern LIMEN_API std::recursive_mutex mutex; // the map's: the async thread loads into it while the main thread reads it

		extern LIMEN_API ext::json::Value metadata;
	
		limen::asset::Payload LIMEN_API resolveToPayload( const limen::stl::string&, const limen::stl::string& = "" );
		// where a file's export goes. A model's beside it under data/ (maps/x.bsp: maps/x.pack; unpacked: maps/x/graph.json). One from a mount at its path
		// there as data/ lays it out (valve://models/x.mdl: mdl://x.pack, valve://sound/x.wav: snd://x.wav), under scenes/ where that is none of data/'s
		// (valve://maps/x.bsp: scene://maps/x.pack); exportLayoutOf: that as data/ lays it out. Another file under data/ is its own
		limen::stl::string LIMEN_API exportOf( const limen::stl::string& source, bool packed = true );
		limen::stl::string LIMEN_API exportLayoutOf( const limen::stl::string& source, bool packed = true );
		// a model's name without its form, what its export and what is named after it are named by: maps/x.bsp, maps/x/graph.json, maps/x.pack/graph.json are maps/x
		limen::stl::string LIMEN_API exportBase( const limen::stl::string& source );
		// a file, or its export where this build can't read it or where what has its export is over what has it (a game's archives)
		limen::stl::string LIMEN_API readable( const limen::stl::string& uri );
		// an image only an add-on reads, exported as a picture the engine reads (limen::editor's export): <its file's export>.png, a part of a file
		// <its file's export>.<selector>.png (x.pcx#frames: x.frames.png); `layout`: as data/ lays it out
		limen::stl::string LIMEN_API pictureExportOf( const limen::stl::string& uri, bool layout = false );
		// what is written there: a PNG of it, its layers said, its rows as the engine's PNG reading turns them back (read, it is as the add-on read it)
		limen::stl::vector<uint8_t> LIMEN_API pictureOf( const pod::Image& );
		// `file#selector`: the file's payload, the part its selector; where nothing here reads the file (its add-on off), the part's exported picture
		limen::asset::Payload LIMEN_API resolvePart( const limen::stl::string& uri );
		// converts an image or sound to the Dreamcast's .dtex or .adp in cache://, which a disc is staged from, unless a newer one is there,
		// as its loader would on read; false when it is neither or nothing could be converted, this build converts none
		// convertAll does every one under a folder, covering what no pc load converted like sounds a script names or menu-only images; how many there are
		bool LIMEN_API convert( const limen::stl::string& filename );
		// a picture or a sound as the Dreamcast reads it, a .dtex or a .adp: what the disc's cache and an export's packs hold (empty: this build converts none)
		limen::stl::vector<uint8_t> LIMEN_API dreamcastOf( const pod::Image&, const limen::stl::string& name );
		limen::stl::vector<uint8_t> LIMEN_API dreamcastOf( const limen::stl::string& sound );
		// a generated image, a model's own named as a file `name` beside it, converted into the cache like a file's; redone when `source` is newer
		bool LIMEN_API convert( const pod::Image& image, const limen::stl::string& name, const limen::stl::string& source );
		size_t LIMEN_API convertAll( const limen::stl::string& folder );
		bool LIMEN_API isExpected( const limen::asset::Payload&, limen::asset::Type expected );

		// URL or file path
		void LIMEN_API processQueue();
		void LIMEN_API processIO();
		
		void LIMEN_API processIO( const limen::asset::Read::container_t& pendingReads, bool async = limen::asset::asyncQueue, bool wait = false );
		void LIMEN_API processIO( const limen::asset::Stream::container_t& pendingStreams, bool async = limen::asset::asyncQueue, bool wait = false );
		void LIMEN_API processIO( const limen::asset::Read::container_t& pendingReads, const limen::asset::Stream::container_t& pendingStreams, bool async = limen::asset::asyncQueue, bool wait = false );

		void LIMEN_API cache( const limen::asset::callback_t&, const limen::asset::Payload& );
		void LIMEN_API load( const limen::asset::callback_t&, const limen::asset::Payload& );

		void LIMEN_API read( const limen::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void LIMEN_API read( const limen::stl::string& filename, size_t offset, size_t length, std::function<void(limen::stl::vector<uint8_t>&&)> callback );
		void LIMEN_API stream( const limen::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		void LIMEN_API read( limen::asset::Read::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void LIMEN_API read( limen::asset::Read::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, std::function<void(limen::stl::vector<uint8_t>&&)> callback );
		void LIMEN_API stream( limen::asset::Stream::container_t& container, const limen::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		limen::stl::string LIMEN_API cache( limen::asset::Payload& );
		limen::stl::string LIMEN_API load( limen::asset::Payload& );

		bool LIMEN_API has( const limen::stl::string& url );
		bool LIMEN_API has( const limen::asset::Payload& payload );

		limen::asset::userdata_t& LIMEN_API get( const limen::stl::string& url );
		limen::asset::userdata_t LIMEN_API release( const limen::stl::string& url );
		void LIMEN_API remove( const limen::stl::string& url );

		template<typename T>
		T& get( const limen::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
			if ( !limen::asset::has( url ) ) {
				limen::asset::map[url] = limen::userdata::create<T>();
			}

			return limen::userdata::get<T>( limen::asset::map[url] );
		}
		template<typename T>
		T& get( limen::asset::Payload& payload ) {
			return payload.asComponent && payload.object ? limen::Entity::resolve( payload.object ).getComponent<T>() : limen::asset::get<T>( payload.filename );
		}

		template<typename T>
		T& add( const limen::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
			limen::asset::map[url] = limen::userdata::create<T>();
			return limen::asset::get<T>( url );
		}
		template<typename T>
		T& add( const limen::stl::string& url, const T& copy ) {
			std::lock_guard<std::recursive_mutex> lock( limen::asset::mutex );
			limen::asset::map[url] = limen::userdata::create<T>( copy );
			return limen::asset::get<T>( url );
		}

		// what reads a kind of file into a T, by its name ("graph.json") or its extension ("png"): the core's and each importer's, registered at static initialization
		struct LIMEN_API Loader {
			limen::asset::Type type = limen::asset::Type::UNKNOWN;
			TYPE_HASH_T kind = {}; // the T
			std::function<bool( limen::asset::Payload& )> load; // into what the payload is for: its object's component, else the map's entry under its filename
			uint64_t owner = 0; // the init service that registered it (0: the engine), set by registerLoader
		};
		// (a key reads as more than one kind: the first registered is what it is, when not asked as a kind). A kind registered again by
		// another service (an addon's) is read by that one until it is unregistered, and the one before it again after
		bool LIMEN_API registerLoader( const limen::stl::vector<limen::stl::string>& keys, const limen::asset::Loader& );
		bool LIMEN_API unregisterLoader( const limen::stl::vector<limen::stl::string>& keys, TYPE_HASH_T kind );
		const limen::asset::Loader* LIMEN_API loaderOf( const limen::stl::string& filename ); // NULL: none
		const limen::asset::Loader* LIMEN_API loaderOf( const limen::stl::string& filename, TYPE_HASH_T kind ); // the one that reads it as that kind
		const limen::asset::Loader* LIMEN_API loaderOf( limen::asset::Type ); // the first of that kind
		bool LIMEN_API exists( const limen::stl::string& filename ); // (what the front door asks before it reads: a file that is not there is none, not an assertion)
		template<typename T>
		bool registerLoader( limen::asset::Type type, const limen::stl::vector<limen::stl::string>& keys, std::function<bool( T&, limen::asset::Payload& )> load ) {
			return limen::asset::registerLoader( keys, limen::asset::Loader{ type, TYPE_HASH(T), [load]( limen::asset::Payload& payload ) {
				// (a part of a file is the map's under its whole URI, `file#selector`)
				T& asset = payload.asComponent && payload.object.pointer ? payload.object.pointer->getComponent<T>() : limen::asset::get<T>( payload.selector.empty() ? payload.filename : payload.filename + "#" + payload.selector );
				return load( asset, payload );
			} } );
		}

		// the front door: what `uri` is, read as a T now (once: what the map has under it is given again); NULL: no loader reads it as a T, or it failed
		// `file#selector` is a part of a file its importer reads alone (a Source material's albedo, a model's image...)
		template<typename T>
		T* load( const limen::stl::string& uri ) {
			auto payload = limen::asset::resolvePart( uri );
			const auto* loader = limen::asset::loaderOf( payload.filename, TYPE_HASH(T) );
			if ( !loader ) return NULL;
			const limen::stl::string key = payload.selector.empty() ? payload.filename : payload.filename + "#" + payload.selector;
			if ( limen::asset::has( key ) ) return &limen::asset::get<T>( key );
			if ( !limen::asset::exists( payload.filename ) ) return NULL;
			payload.type = loader->type;
			payload.async = false;
			if ( !loader->load( payload ) ) { limen::asset::remove( key ); return NULL; }
			return &limen::asset::get<T>( key );
		}
	}
}

namespace pod {
	namespace payloads {
		typedef limen::asset::Payload assetLoad;
	}
}