#pragma once

#include <uf/utils/http/http.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/resolvable/resolvable.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/image/image.h>
#include <functional>
#include <mutex>

#include "payload.h"

namespace uf {
	namespace asset {
		typedef uf::Hooks::name_t callback_t;
		struct Job {
			typedef uf::stl::vector<Job> container_t;

			uf::asset::callback_t callback = "";
			uf::stl::string type = "";
			uf::asset::Payload payload = {};
		};
		struct Read {
			typedef uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Read>> container_t;

			size_t offset;
			size_t length;
			uint8_t* dest;
			std::function<void()> callback;
			std::function<void(uf::stl::vector<uint8_t>&&)> callbackBuffered;
		};
		struct Stream {
			typedef uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Stream>> container_t;

			size_t offset;
			size_t length;
			size_t chunkSize;
			std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback;
		};

		typedef pod::PointeredUserdata userdata_t;

		extern UF_API bool assertionLoad;
		extern UF_API bool asyncQueue;
		extern UF_API bool deferQueues;
		
		extern UF_API uf::stl::unordered_map<uf::stl::string, uf::asset::userdata_t> map;
		extern UF_API std::recursive_mutex mutex; // the map's: the async thread loads into it while the main thread reads it

		extern UF_API uf::Serializer metadata;
	
		uf::asset::Payload UF_API resolveToPayload( const uf::stl::string&, const uf::stl::string& = "" );
		// where a file's export goes. A model's beside it under data/ (maps/x.bsp: maps/x.pack; unpacked: maps/x/graph.json). One from a mount at its path
		// there as data/ lays it out (valve://models/x.mdl: mdl://x.pack, valve://sound/x.wav: snd://x.wav), under scenes/ where that is none of data/'s
		// (valve://maps/x.bsp: scene://maps/x.pack); exportLayoutOf: that as data/ lays it out. Another file under data/ is its own
		uf::stl::string UF_API exportOf( const uf::stl::string& source, bool packed = true );
		uf::stl::string UF_API exportLayoutOf( const uf::stl::string& source, bool packed = true );
		// a model's name without its form, what its export and what is named after it are named by: maps/x.bsp, maps/x/graph.json, maps/x.pack/graph.json are maps/x
		uf::stl::string UF_API exportBase( const uf::stl::string& source );
		// a file, or its export where this build can't read it or where what has its export is over what has it (a game's archives)
		uf::stl::string UF_API readable( const uf::stl::string& uri );
		// converts an image or sound to the Dreamcast's .dtex or .adp in cache://, which a disc is staged from, unless a newer one is there,
		// as its loader would on read; false when it is neither or nothing could be converted, this build converts none
		// convertAll does every one under a folder, covering what no pc load converted like sounds a script names or menu-only images; how many there are
		bool UF_API convert( const uf::stl::string& filename );
		// a generated image, a model's own named as a file `name` beside it, converted into the cache like a file's; redone when `source` is newer
		bool UF_API convert( const uf::Image& image, const uf::stl::string& name, const uf::stl::string& source );
		size_t UF_API convertAll( const uf::stl::string& folder );
		bool UF_API isExpected( const uf::asset::Payload&, uf::asset::Type expected );

		// URL or file path
		void UF_API processQueue();
		void UF_API processIO();
		
		void UF_API processIO( const uf::asset::Read::container_t& pendingReads, bool async = uf::asset::asyncQueue, bool wait = false );
		void UF_API processIO( const uf::asset::Stream::container_t& pendingStreams, bool async = uf::asset::asyncQueue, bool wait = false );
		void UF_API processIO( const uf::asset::Read::container_t& pendingReads, const uf::asset::Stream::container_t& pendingStreams, bool async = uf::asset::asyncQueue, bool wait = false );

		void UF_API cache( const uf::asset::callback_t&, const uf::asset::Payload& );
		void UF_API load( const uf::asset::callback_t&, const uf::asset::Payload& );

		void UF_API read( const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void UF_API read( const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback );
		void UF_API stream( const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		void UF_API read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, uint8_t* dest, std::function<void()> callback = {} );
		void UF_API read( uf::asset::Read::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, std::function<void(uf::stl::vector<uint8_t>&&)> callback );
		void UF_API stream( uf::asset::Stream::container_t& container, const uf::stl::string& filename, size_t offset, size_t length, size_t chunkSize, std::function<bool(const uint8_t* data, size_t size, size_t fileOffset)> callback );

		uf::stl::string UF_API cache( uf::asset::Payload& );
		uf::stl::string UF_API load( uf::asset::Payload& );

		bool UF_API has( const uf::stl::string& url );
		bool UF_API has( const uf::asset::Payload& payload );

		uf::asset::userdata_t& UF_API get( const uf::stl::string& url );
		uf::asset::userdata_t UF_API release( const uf::stl::string& url );
		void UF_API remove( const uf::stl::string& url );

		template<typename T>
		T& get( const uf::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			if ( !uf::asset::has( url ) ) {
				uf::asset::map[url] = uf::pointeredUserdata::create<T>();
			}

			return uf::pointeredUserdata::get<T>( uf::asset::map[url] );
		}
		template<typename T>
		T& get( uf::asset::Payload& payload ) {
			return payload.asComponent && payload.object ? uf::Entity::resolve( payload.object ).getComponent<T>() : uf::asset::get<T>( payload.filename );
		}

		template<typename T>
		T& add( const uf::stl::string& url ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			uf::asset::map[url] = uf::pointeredUserdata::create<T>();
			return uf::asset::get<T>( url );
		}
		template<typename T>
		T& add( const uf::stl::string& url, const T& copy ) {
			std::lock_guard<std::recursive_mutex> lock( uf::asset::mutex );
			uf::asset::map[url] = uf::pointeredUserdata::create<T>( copy );
			return uf::asset::get<T>( url );
		}

		// what reads a kind of file into a T, by its name ("graph.json") or its extension ("png"): the core's and each importer's, registered at static initialization
		struct UF_API Loader {
			uf::asset::Type type = uf::asset::Type::UNKNOWN;
			TYPE_HASH_T kind = {}; // the T
			std::function<bool( uf::asset::Payload& )> load; // into what the payload is for: its object's component, else the map's entry under its filename
		};
		bool UF_API registerLoader( const uf::stl::vector<uf::stl::string>& keys, const uf::asset::Loader& ); // (a key reads as more than one kind: the first registered is what it is, when not asked as a kind)
		const uf::asset::Loader* UF_API loaderOf( const uf::stl::string& filename ); // NULL: none
		const uf::asset::Loader* UF_API loaderOf( const uf::stl::string& filename, TYPE_HASH_T kind ); // the one that reads it as that kind
		const uf::asset::Loader* UF_API loaderOf( uf::asset::Type ); // the first of that kind
		bool UF_API exists( const uf::stl::string& filename ); // (what the front door asks before it reads: a file that is not there is none, not an assertion)
		template<typename T>
		bool registerLoader( uf::asset::Type type, const uf::stl::vector<uf::stl::string>& keys, std::function<bool( T&, uf::asset::Payload& )> load ) {
			return uf::asset::registerLoader( keys, uf::asset::Loader{ type, TYPE_HASH(T), [load]( uf::asset::Payload& payload ) {
				// (a part of a file is the map's under its whole URI, `file#selector`)
				T& asset = payload.asComponent && payload.object.pointer ? payload.object.pointer->getComponent<T>() : uf::asset::get<T>( payload.selector.empty() ? payload.filename : payload.filename + "#" + payload.selector );
				return load( asset, payload );
			} } );
		}

		// the front door: what `uri` is, read as a T now (once: what the map has under it is given again); NULL: no loader reads it as a T, or it failed
		// `file#selector` is a part of a file its importer reads alone (a Source material's albedo, a model's image...)
		template<typename T>
		T* load( const uf::stl::string& uri, const uf::Serializer& metadata = {} ) {
			const size_t hash = uri.find( '#' );
			auto payload = uf::asset::resolveToPayload( hash == uf::stl::string::npos ? uri : uri.substr( 0, hash ) );
			if ( hash != uf::stl::string::npos ) payload.selector = uri.substr( hash + 1 );
			const auto* loader = uf::asset::loaderOf( payload.filename, TYPE_HASH(T) );
			if ( !loader ) return NULL;
			const uf::stl::string key = payload.selector.empty() ? payload.filename : payload.filename + "#" + payload.selector;
			if ( uf::asset::has( key ) ) return &uf::asset::get<T>( key );
			if ( !uf::asset::exists( payload.filename ) ) return NULL;
			payload.type = loader->type;
			payload.metadata = metadata;
			payload.async = false;
			if ( !loader->load( payload ) ) { uf::asset::remove( key ); return NULL; }
			return &uf::asset::get<T>( key );
		}
	}
}

namespace pod {
	namespace payloads {
		typedef uf::asset::Payload assetLoad;
	}
}