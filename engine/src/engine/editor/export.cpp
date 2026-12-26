#include <limen/engine/addon/addon.h>
#include <limen/utils/image/image.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/utils/memory/map.h>
#include "common.h"

#if LIMEN_USE_IMGUI
// exporting the scene or the selection as a prefab
namespace limen::editor::internal {
	// the World tab's Export: the scene's exporter settings (metadata `exporter`, saved like any change), used for every model it loads
	limen::stl::string exportResult;
	int exportPending = 0;
	// converts data/ content no scene names (a script's sounds, a menu's images) to Dreamcast formats in cache://, which a disc is staged from
	limen::stl::string convertBase() {
		const size_t sounds = limen::asset::convertAll( "snd://" ), images = limen::asset::convertAll( "tex://" );
		const size_t descriptions = limen::description::convertAll( "ent://" ) + limen::description::convertAll( "scene://" );
		return FMT_FORMAT( "{} sounds, {} images and {} descriptions of data/ as the Dreamcast reads them (in cache://, for the disc)", sounds, images, descriptions );
	}
	// the scene's exporter (`exporter.*`, the Export section's rows), applied over each model's own
	limen::graph::Exporter sceneExporter() {
		const auto bound = limen::property::find( limen::scene::current(), "exporter.pack" );
		return bound.binding && bound.object && bound.binding->table == &limen::graph::Exporter::properties() ? *(const limen::graph::Exporter*) bound.object : limen::graph::Exporter{};
	}
	// a copy written one way: into a pack being built, or a path
	limen::graph::Exporter exporterTo( limen::graph::Exporter exporter, bool pack, const limen::stl::string& into, const limen::stl::string& path ) {
		exporter.pack = pack;
		exporter.into = into;
		exporter.path = into.empty() ? path : limen::stl::string();
		return exporter;
	}
	// the pages a name of %i for the page names (a lightmap's), each in any form of its extension (a .png's .dtex too)
	limen::stl::vector<limen::stl::string> pagesOf( const limen::stl::string& pattern ) {
		limen::stl::vector<limen::stl::string> pages;
		const auto folder = ::directoryOf( pattern );
		const auto number = pattern.find( "%i", folder.size() );
		if ( number == limen::stl::string::npos ) return pages;
		const auto head = pattern.substr( folder.size(), number - folder.size() ), tail = pattern.substr( number + 2 );
		const auto stem = tail.substr( 0, tail.rfind( '.' ) ) + ".";
		limen::stl::string prefix, relative;
		limen::io::splitUri( folder, prefix, relative );
		for ( const auto& f : limen::vfs::list( folder, "", false ) ) {
			const auto name = limen::io::filename( f );
			size_t digits = head.size();
			while ( digits < name.size() && std::isdigit( (unsigned char) name[digits] ) ) ++digits;
			if ( name.starts_with( head ) && digits > head.size() && name.compare( digits, stem.size(), stem ) == 0 ) pages.emplace_back( prefix + f );
		}
		return pages;
	}
	// a description whose assets that load `from` load `to` instead, its inline entities' and node deltas' too
	void referTo( limen::description::Description& d, const limen::stl::string& from, const limen::stl::string& to ) {
		for ( auto& asset : d.assets ) if ( limen::io::normalize( asset.uri ) == from ) asset.uri = to;
		for ( auto& entity : d.entities ) ::referTo( entity, from, to );
		for ( auto& delta : d.deltas ) ::referTo( delta, from, to );
	}
	// exports the scene into its pack, limen::pack::ofScene (its own map's export, else scene://<name>.pack): the scene's own files it reads, with their
	// edits, in its folder's layout, and the map's graph at the root when a file the pack holds loads it, referring to it as that graph; not the player,
	// which the scene spawns
	limen::stl::string exportScene() {
		auto& scene = limen::scene::current();
		const auto exporter = ::sceneExporter();
		const bool packed = exporter.pack, everything = exporter.everything;
		const auto sceneFile = scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string( "" );
		const auto folder = ::directoryOf( sceneFile );
		if ( folder.empty() ) return "not exported: the scene has no file";
		// its map: the scene's own instance, else the mapper's, else the first it loads
		limen::Object* map = limen::graph::instanceOf( scene ) ? &scene : ::findMap();
		if ( !map ) scene.process( [&]( limen::Entity* e ) { if ( !map && e != &scene.getPlayer() && limen::graph::instanceOf( *e ) ) map = &e->as<limen::Object>(); } );
		limen::stl::string source;
		if ( map ) {
			auto list = limen::graph::sourcesOf( *map );
			if ( list.empty() ) list = limen::graph::exportsOf( *map );
			if ( !list.empty() ) source = list.front();
		}
		limen::stl::string name = scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().name : limen::stl::string( "" );
		if ( limen::string::lowercase( name ).ends_with( LIMEN_PACK_SUFFIX ) ) name.resize( name.size() - LIMEN_PACK_SUFFIX_SIZE );
		if ( source.empty() && !packed ) return "not exported: a scene with no map is its own folder (Save writes it)";
		const auto file = limen::pack::ofScene( name, folder, source, packed, ::packOf() );
		if ( file.empty() ) return "not exported: the scene has no name";
		if ( !packed && ::directoryOf( file ) == folder ) return "not exported: unpacked, a scene whose map is another's is its own folder (Save writes it)";
		const auto out = packed ? limen::stl::string() : ::directoryOf( file );

		static size_t serial = 0;
		const auto uri = FMT_FORMAT( "scene{}://", serial++ );
		auto collector = std::make_shared<limen::pack::Collector>();
		const auto collecting = packed ? limen::vfs::mount( limen::pack::collect( uri, collector ) ).hash : 0;
		const auto into = packed ? uri : out;
		limen::stl::vector<limen::stl::string> lines;
		// exporter.addons common: what an add-on serves or reads goes into its common pack (limen::pack::commonOf), each written through a collector
		// of its own, laid out as data/ as a pack of everything has it; added to what the common pack had
		struct Common { limen::stl::string uri; std::shared_ptr<limen::pack::Collector> collector; size_t mount = 0, files = 0; };
		const bool toCommon = exporter.addons == "common";
		limen::stl::map<limen::stl::string, Common> commons; // by its add-on's folder
		const auto commonFor = [&]( const limen::stl::string& addon ) -> Common& {
			limen::stl::string folder = addon;
			for ( const auto& listed : limen::addon::list() ) if ( listed.name == addon && listed.root.starts_with( "addons://" ) ) folder = listed.root.substr( 9, listed.root.find( '/', 9 ) - 9 );
			auto& common = commons[folder];
			if ( !common.collector ) {
				common.uri = FMT_FORMAT( "common{}://", serial++ );
				common.collector = std::make_shared<limen::pack::Collector>();
				common.mount = limen::vfs::mount( limen::pack::collect( common.uri, common.collector ) ).hash;
			}
			return common;
		};
		const auto put = [&]( const limen::stl::string& path, const void* data, size_t size, limen::pack::Format format, Common* common = nullptr ) {
			if ( !packed && !common ) return limen::io::write( out + path, data, size ) == size;
			auto& to = common ? *common->collector : *collector;
			const bool metadata = format == limen::pack::Format::JSON || format == limen::pack::Format::MSGPACK;
			std::lock_guard<std::mutex> lock( to.mutex );
			return to.writer.put( path, data, size, format, metadata ? limen::pack::Compression::LZ4 : limen::pack::Compression::NONE, "", path.ends_with( ".bin" ) ? limen::pack::flags::RANGED : 0 );
		};
		// a picture's or a sound's Dreamcast form beside it in a pack (X.dtex, X.adp, which the Dreamcast reads first), unless the export is the pc's
		const auto putDreamcast = [&]( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes, Common* common ) {
			if ( exporter.target == "pc" || bytes.empty() || ( !packed && !common ) ) return;
			put( limen::io::replace_extension( path, limen::io::extension( path ) == "png" ? "dtex" : "adp" ), bytes.data(), bytes.size(), limen::pack::Format::RAW, common );
		};

		// the map into the pack: exported from its source when it is loadable here, else its existing export copied
		const auto embedMap = [&]{
			const auto extension = limen::string::lowercase( limen::io::extension( source, -1 ) );
			const bool exported = extension == LIMEN_PACK_EXTENSION || limen::io::filename( source ).starts_with( "graph." );
			const auto* loader = limen::asset::loaderOf( source );
			if ( !exported && loader && limen::vfs::priorityOf( source ) != INT_MIN ) {
				const auto with = ::exporterTo( exporter, false, packed ? into : limen::stl::string(), limen::asset::exportOf( source, true ) );
				if ( limen::graph::exportFrom( source, limen::graph::descriptionOf( *map ), with ).empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", source ) );
				// its lightmaps, beside its source on disk: its own pages, not other models', named as its graph reads them where it is exported to (a
				// default name is its file's: lightmap.<source>.0.png is the pack's lightmap.world.0.png)
				if ( limen::vfs::isPhysical( source ) ) {
					const auto own = limen::io::filename( limen::graph::lightmapsOf( *map ) );
					auto readAs = limen::graph::lightmapsOf( *map, packed ? file + "/graph.json" : out + "graph.json" );
					if ( readAs.starts_with( "./" ) ) readAs.erase( 0, 2 );
					const auto ownHead = own.substr( 0, own.find( "%i" ) ), readHead = readAs.substr( 0, readAs.find( "%i" ) );
					for ( const auto& page : ::pagesOf( limen::io::directory( source ) + own ) ) {
						const auto lightmap = readHead + limen::io::filename( page ).substr( ownHead.size() );
						limen::stl::vector<uint8_t> bytes;
						if ( limen::vfs::read( page, bytes ) ) put( lightmap, bytes.data(), bytes.size(), limen::pack::nameOf( lightmap ).format );
					}
				}
			} else if ( const auto from = ::directoryOf( source ); packed || from != out ) {
				// an existing export: its files, from its folder or pack (the pack a graph in one is read from: the scene's own, loaded from it)
				const auto inPackAt = source.find( LIMEN_PACK_SUFFIX "/" );
				const auto packFile = extension == LIMEN_PACK_EXTENSION ? source : inPackAt != limen::stl::string::npos ? source.substr( 0, inPackAt + LIMEN_PACK_SUFFIX_SIZE ) : limen::stl::string();
				if ( !packFile.empty() ) {
					const auto reader = limen::pack::containerOf( packFile );
					limen::stl::vector<uint8_t> bytes;
					if ( reader ) for ( const auto& entry : reader->entries() ) {
						if ( entry.path == "pack.json" || !reader->read( entry, bytes ) ) continue;
						if ( packed ) {
							// JSON entries, descriptions or the graph's, packed as native bytes
							auto format = entry.format;
							if ( format == limen::pack::Format::JSON || format == limen::pack::Format::MSGPACK ) {
								ext::json::Value json;
								ext::json::DecodingSettings settings;
								settings.encoding = format == limen::pack::Format::MSGPACK ? "msgpack" : "json";
								ext::json::decode( json, bytes, settings );
								limen::stl::vector<uint8_t> native;
								if ( limen::pack::encodeJson( entry.path, json, packFile + "/" + entry.path, native ) ) { bytes = std::move( native ); format = limen::pack::Format::NATIVE; }
							}
							std::lock_guard<std::mutex> lock( collector->mutex );
							collector->writer.put( entry.path, bytes.data(), bytes.size(), format, entry.compression == limen::pack::Compression::NONE || format == limen::pack::Format::NATIVE ? limen::pack::Compression::NONE : limen::pack::Compression::LZ4, entry.variant, entry.flags );
						} else put( limen::pack::looseOf( entry.path, entry.variant ), bytes.data(), bytes.size(), entry.format );
					}
					else lines.emplace_back( FMT_FORMAT( "{}: could not be read", packFile ) );
				} else if ( packed ) {
					std::lock_guard<std::mutex> lock( collector->mutex );
					collector->writer.addFolder( from );
				} else {
					limen::stl::string prefix, relative;
					limen::io::splitUri( from, prefix, relative );
					for ( const auto& f : limen::vfs::list( from, "", true ) ) {
						limen::stl::vector<uint8_t> bytes;
						if ( limen::vfs::read( prefix + f, bytes ) ) limen::io::write( out + ( prefix + f ).substr( from.size() ), bytes.data(), bytes.size() );
					}
				}
			}
		};

		// what the scene reads: its own files (in its folder: the scene file, the player it spawns, what they name), its own models (exported beside where
		// they sit in it), and whatever those, entity descriptions and model nodes name: imports, child files, assets, and what their file properties
		// name (limen::property::Property::files); a description goes into a pack as bytes, into a folder as JSON
		limen::stl::unordered_map<limen::stl::string, Unsaved> changed;
		const auto unsaved = ::save( &changed );
		for ( const auto& line : limen::string::split( unsaved, "\n" ) ) if ( line.find( "not saved" ) != limen::stl::string::npos ) lines.emplace_back( line );
		const auto inFolder = [&]( const limen::stl::string& f ) { return limen::io::normalize( f ).starts_with( limen::io::normalize( folder ) ); };
		const auto mapSource = limen::io::normalize( source );
		limen::stl::vector<limen::stl::string> files{ sceneFile }, ownModels, uses;
		limen::stl::unordered_set<limen::stl::string> descriptions{ sceneFile };
		if ( limen::vfs::exists( folder + "player.json" ) ) { files.emplace_back( folder + "player.json" ); descriptions.insert( folder + "player.json" ); }
		limen::stl::unordered_set<limen::stl::string> mapUsers; // the files that load the map, which the export's graph.json stands for in those it holds
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> namedBy; // asset -> first file that loads it, for its description when none of it is spawned
		// a reference, resolved: the map noted, a lightmap's pages each, an entry of another
		// pack its pack, else a file there listed as the scene's own, its own model, or one it uses
		const std::function<void( const limen::stl::string&, const limen::stl::string&, bool )> reference = [&]( const limen::stl::string& uri, const limen::stl::string& from, bool description ) {
			if ( uri.empty() || uri.size() > 512 ) return;
			// a part of a file (`x.pcx#frames`): the file is looked for, the part kept
			const size_t hash = uri.find( '#' );
			const limen::stl::string part = hash == limen::stl::string::npos ? "" : uri.substr( hash ), whole = uri.substr( 0, hash );
			// the file named, not the form the renderer draws best (a pack holds each form: an image and its Dreamcast variant), else the form there is
			auto at = limen::io::normalize( limen::io::locate( whole ) );
			if ( !limen::vfs::exists( at ) ) at = limen::io::normalize( limen::io::resolveURI( whole ) );
			if ( !source.empty() && at == mapSource ) { if ( !from.empty() ) mapUsers.insert( from ); return; }
			if ( !::inPack( at ).empty() || ( !packed && at.starts_with( ::directoryOf( file ) ) ) ) return;
			if ( at.find( "%i" ) != limen::stl::string::npos ) { for ( const auto& page : ::pagesOf( at ) ) reference( page, from, false ); return; }
			if ( const auto in = at.find( LIMEN_PACK_SUFFIX "/" ); in != limen::stl::string::npos ) { at.resize( in + LIMEN_PACK_SUFFIX_SIZE ); description = false; } // an exported prefab's description
			if ( !limen::vfs::exists( at ) ) return;
			const auto* loader = limen::asset::loaderOf( at );
			const bool model = part.empty() && loader && loader->type == limen::asset::Type::GRAPH && !limen::io::filename( at ).starts_with( "graph." ) && limen::string::lowercase( limen::io::extension( at, -1 ) ) != LIMEN_PACK_EXTENSION;
			if ( !part.empty() ) at += part, description = false;
			auto& list = !inFolder( at ) ? uses : model ? ownModels : files;
			if ( std::find( list.begin(), list.end(), at ) == list.end() ) list.emplace_back( at );
			if ( description && !model ) descriptions.insert( at );
		};
		// a file a property names, resolved against `root` (a JSON one a description, as an asset's is)
		const auto named = [&]( const limen::stl::string& name, const limen::stl::string& root, const limen::stl::string& from ) {
			// a sound by a scheme (`tags:`, `schema:`, `script:`): the waves it resolves to, as the scene's map resolves them (a Dark mission's schemas)
			if ( const auto colon = name.find( ':' ); colon != limen::stl::string::npos && name.compare( colon, 3, "://" ) != 0 ) {
				limen::sound::Resolved resolved;
				if ( limen::sound::resolve( name, map, resolved ) ) for ( const auto& wave : resolved.waves ) reference( limen::io::locate( wave, root ), from, false );
				return;
			}
			const auto uri = name.empty() ? name : limen::io::locate( name, root );
			reference( uri, from, limen::string::lowercase( limen::io::extension( uri, -1 ) ) == "json" );
		};
		// what a description names: its imports and child files, as descriptions, its assets, and its file properties' files resolved against `root`,
		// its file's folder; its node deltas' and inline entities' too
		const std::function<void( const limen::description::Description&, const limen::stl::string&, const limen::stl::string& )> walk = [&]( const limen::description::Description& d, const limen::stl::string& root, const limen::stl::string& from ) {
			for ( const auto* prefab : d.prefabs ) if ( prefab ) reference( prefab->source, from, true );
			for ( const auto& child : d.children ) reference( child.file, from, true );
			for ( const auto& asset : d.assets ) {
				reference( asset.uri, from, false );
				if ( !from.empty() ) namedBy.emplace( limen::io::normalize( asset.uri ), from );
			}
			limen::description::filesOf( d.values, [&]( const limen::stl::string& name ) { named( name, root, from ); } );
			for ( const auto& delta : d.deltas ) walk( delta, root, from );
			for ( const auto& entity : d.entities ) walk( entity, root, from );
		};
		// a file's description as a save would leave it, else as read; NULL for none
		const auto describedOf = [&]( const limen::stl::string& f ) -> const limen::description::Description* {
			if ( const auto it = changed.find( f ); it != changed.end() && it->second.description ) return it->second.description.get();
			return limen::description::load( f );
		};
		scene.process( [&]( limen::Entity* e ) {
			auto& entity = e->as<limen::Object>();
			const auto root = entity.hasComponent<limen::ObjectBehavior::State>() ? entity.getComponent<limen::ObjectBehavior::State>().system.root : limen::stl::string();
			// a layer read from a file is walked as that file, unless the file is in the scene's pack; one of no file (a node's delta, code's) as its
			// entity resolves it
			if ( const auto* origin = limen::description::originOf( entity ) ) for ( const auto* layer : origin->layers() ) if ( layer ) {
				if ( !layer->source.empty() && ::inPack( layer->source ).empty() ) reference( layer->source, "", true );
				else walk( *layer, layer->source.empty() ? root : limen::io::directory( layer->source ), "" );
			}
			// its scripts' file properties, as they hold them (their keys are kept for them as JSON, read through the tables they declare)
			if ( auto* declarations = limen::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) if ( values.declared ) {
				for ( const auto& property : values.declared->table.properties ) limen::property::filesIn( property, property.in( values.object() ), [&]( const limen::stl::string& name ) { named( name, root, "" ); } );
			}
			if ( !limen::graph::instanceOf( entity ) ) return;
			for ( const auto& node : limen::graph::modelOf( entity ).nodes ) if ( node.description ) walk( *node.description, root, "" );
		});
		// what the descriptions it reads name in turn
		limen::stl::unordered_set<limen::stl::string> walked;
		for ( bool more = true; more; ) {
			more = false;
			for ( const auto* list : { &files, &uses } ) for ( size_t i = 0; i < list->size(); ++i ) {
				const auto f = ( *list )[i];
				if ( !descriptions.count( f ) || !walked.insert( f ).second ) continue;
				if ( const auto* d = describedOf( f ) ) walk( *d, limen::io::directory( f ), f );
				more = true;
			}
		}
		// the map in the pack when a file it holds loads it (the scene's own, or with `everything` any), or the scene is read from this pack; else, from a
		// mount outside data/, exported to data/ beside where its source is laid out, as other models are; data/'s own is read where it is
		const bool embedded = !source.empty() && ( std::any_of( mapUsers.begin(), mapUsers.end(), [&]( const limen::stl::string& f ) { return everything || inFolder( f ); } ) || !::inPack( source ).empty() || source.starts_with( file + "/" ) );
		if ( embedded ) embedMap();
		else if ( !source.empty() && limen::vfs::layoutOf( source ).empty() ) {
			const auto to = limen::graph::exportFrom( source, limen::graph::descriptionOf( *map ), ::exporterTo( exporter, packed, limen::stl::string(), limen::asset::exportOf( source, true ) ) );
			lines.emplace_back( to.empty() ? FMT_FORMAT( "{}: not exported", source ) : "  " + to );
		}
		// a description goes into a pack as bytes, into a folder as its text, a reference of it to the map made the export's graph.json; anything else as is
		const auto write = [&]( const limen::stl::string& f, const limen::stl::string& path, limen::stl::string text, Common* common = nullptr ) {
			const bool json = limen::pack::nameOf( path ).format == limen::pack::Format::JSON;
			if ( ( !packed && !common ) || !json ) {
				// its text patched as a save patches it, its layout and comments kept
				if ( const auto* described = json && embedded && mapUsers.count( f ) ? describedOf( f ) : NULL ) {
					auto mapped = *described;
					::referTo( mapped, mapSource, out + "graph.json" ); // the folder's own, wherever the file is in it
					ext::json::Value parsed;
					ext::json::decode( parsed, text );
					auto before = limen::description::toJson( *described ), after = limen::description::toJson( mapped );
					if ( !::shapeLike( before, parsed, limen::io::directory( f ) ) || !::shapeLike( after, parsed, limen::io::directory( f ) ) || !limen::editor::patchChanges( text, before, after ) ) lines.emplace_back( FMT_FORMAT( "{}: its map not referred to as graph.json", f ) );
				}
				return put( path, text.data(), text.size(), limen::pack::nameOf( path ).format, common );
			}
			// a file not referenced as a description still packs as bytes if all of it parses as one; else it is JSON a script reads
			bool description = descriptions.count( f ) > 0;
			if ( !description ) {
				ext::json::Value document;
				ext::json::decode( document, text );
				limen::description::Report report;
				description = ext::json::isObject( document ) && !document.empty() && [&]{ limen::description::fromJson( document, f, "", &report ); return report.unclaimed.empty() && report.messages.empty(); }();
			}
			const auto* described = description ? describedOf( f ) : NULL;
			if ( !described ) return put( path, text.data(), text.size(), limen::pack::Format::JSON, common );
			auto mapped = *described;
			if ( embedded && mapUsers.count( f ) ) ::referTo( mapped, mapSource, file + "/graph.json" ); // the pack's own, as the pack is read where the scene's folder is
			const auto bytes = limen::description::toStream( mapped );
			auto& to = common ? *common->collector : *collector;
			std::lock_guard<std::mutex> lock( to.mutex );
			return to.writer.put( path, bytes.data(), bytes.size(), limen::pack::Format::NATIVE );
		};
		const auto textOf = [&]( const limen::stl::string& f, limen::stl::string& text ) {
			if ( auto it = changed.find( f ); it != changed.end() ) { text = it->second.text; return true; }
			limen::stl::vector<uint8_t> bytes;
			if ( !limen::vfs::read( f, bytes ) ) { lines.emplace_back( FMT_FORMAT( "{} could not be read", f ) ); return false; }
			text.assign( bytes.begin(), bytes.end() );
			return true;
		};
		size_t count = 0, models = 0, others = 0;
		for ( const auto& f : files ) if ( limen::stl::string text; textOf( f, text ) && write( f, f.substr( folder.size() ), text ) ) ++count;
		const auto descriptionOf = [&]( const limen::stl::string& uri ) {
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
			bool found = false;
			scene.process( [&]( limen::Entity* e ) {
				if ( found || !limen::graph::instanceOf( *e ) ) return;
				const auto sources = limen::graph::sourcesOf( e->as<limen::Object>() );
				if ( std::find( sources.begin(), sources.end(), uri ) != sources.end() ) { out = limen::graph::descriptionOf( e->as<limen::Object>() ); found = true; }
			});
			// an item's view model not in hand (none made of it): as its view loads it, its clips and skin, not as a prop
			if ( !found ) scene.process( [&]( limen::Entity* e ) {
				if ( found || !e->hasComponent<limen::ItemBehavior::State>() ) return;
				const auto view = limen::inventory::viewOf( e->as<limen::Object>() );
				if ( !view || view->assets.empty() || limen::io::normalize( view->assets.front().uri ) != uri ) return;
				auto chain = view->chain();
				std::reverse( chain.begin(), chain.end() );
				for ( const auto* layer : chain ) out.emplace_back( view, layer ); // (the prefabs are the cache's; the view keeps itself)
				found = true;
			});
			// none spawned (a delayed asset, or its region unloaded): the loading file's description, not the template's defaults
			if ( !found ) if ( const auto file = namedBy.find( uri ); file != namedBy.end() ) out = limen::graph::descriptionOf( file->second );
			return out;
		};
		for ( const auto& at : ownModels ) {
			const auto relative = at.substr( folder.size() );
			const auto with = ::exporterTo( exporter, false, packed ? into + ::directoryOf( limen::asset::exportLayoutOf( "data://" + relative, false ) ) : limen::stl::string(), out + limen::asset::exportLayoutOf( "data://" + relative, true ) );
			if ( limen::graph::exportFrom( at, descriptionOf( at ), with ).empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", at ) ); else ++models;
		}
		// everything else: with `everything`, in data/'s export layout (models exported, files as is); otherwise game-archive files are written to data/,
		// where data/'s own already are
		// what an add-on serves (from its mount, or a file only its loader reads), as exporter.addons says: required, left to it, which loading the
		// export then needs; packed, in it, the add-on still needed for a file only its loader reads (a model is exported as the engine's own)
		const bool leftToAddons = exporter.addons == "require";
		limen::stl::vector<limen::stl::string> needed;
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> neededFor; // an add-on: the files that need it
		const auto need = [&]( const limen::stl::string& addon, const limen::stl::string& file ) {
			if ( addon.empty() ) return;
			if ( std::find( needed.begin(), needed.end(), addon ) == needed.end() ) needed.emplace_back( addon );
			neededFor[addon].emplace_back( file );
		};
		for ( const auto& at : uses ) {
			const limen::stl::string file = at.substr( 0, at.find( '#' ) ); // (a part of a file: what the file is, the part read through what reads it)
			const auto servedBy = limen::addon::mountOf( file ), readBy = limen::addon::readerOf( file ), addon = servedBy.empty() ? readBy : servedBy;
			if ( leftToAddons && !addon.empty() ) { need( addon, at ); continue; }
			Common* common = toCommon && !addon.empty() ? &commonFor( addon ) : nullptr;
			const bool all = everything || common, inPack = packed || common; // (a common pack is laid out as everything is)
			const bool mounted = limen::vfs::layoutOf( file ).empty();
			if ( !all && !mounted ) continue;
			if ( common ) ++common->files;
			const auto* loader = limen::asset::loaderOf( file );
			// an image only an add-on reads, a part of one (a bitmap animation's frames, its layers), as a picture the engine reads where its copy would
			// be (limen::asset::pictureExportOf), which limen::asset::readable and resolvePart take when nothing reads the file
			if ( loader && loader->type == limen::asset::Type::IMAGE && !readBy.empty() ) {
				const auto* image = limen::asset::load<pod::Image>( at );
				if ( image && !image->pixels.empty() ) {
					const auto png = limen::asset::pictureOf( *image );
					if ( all ) {
						put( limen::asset::pictureExportOf( at, true ), png.data(), png.size(), limen::pack::Format::RAW, common );
						if ( image->layers <= 1 ) putDreamcast( limen::asset::pictureExportOf( at, true ), limen::asset::dreamcastOf( *image, at ), common ); // (frames are cut from its pixels)
					} else limen::io::write( limen::asset::pictureExportOf( at ), png.data(), png.size() );
					++others;
					continue;
				}
			}
			if ( file != at ) { if ( loader ) need( readBy, at ); continue; }
			if ( loader && loader->type != limen::asset::Type::GRAPH ) need( readBy, at );
			if ( loader && loader->type == limen::asset::Type::GRAPH ) {
				const auto with = ::exporterTo( exporter, all ? false : packed, all && inPack ? ( common ? common->uri : into ) + ::directoryOf( limen::asset::exportLayoutOf( at, false ) ) : limen::stl::string(), all ? ( common ? limen::stl::string() : out ) + limen::asset::exportLayoutOf( at, true ) : limen::asset::exportOf( at, true ) );
				const auto to = limen::graph::exportFrom( at, descriptionOf( at ), with );
				if ( to.empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", at ) );
				else { ++models; if ( !all ) lines.emplace_back( "  " + to ); }
				continue;
			}
			limen::stl::string text;
			if ( !textOf( at, text ) ) continue;
			if ( all ) {
				write( at, limen::asset::exportLayoutOf( at ), text, common );
				if ( loader && loader->type == limen::asset::Type::AUDIO ) putDreamcast( limen::asset::exportLayoutOf( at ), limen::asset::dreamcastOf( at ), common );
			} else {
				limen::io::write( limen::asset::exportOf( at ), text.data(), text.size() );
				lines.emplace_back( "  " + limen::asset::exportOf( at ) );
			}
			++others;
		}

		// each common pack: what it had, what this export wrote over it, written again and mounted (its readers repointed)
		for ( auto& [ folder, common ] : commons ) {
			limen::vfs::unmount( common.mount );
			const auto commonFile = limen::pack::commonOf( folder );
			auto& writer = common.collector->writer;
			const size_t written = writer.size();
			limen::pack::Reader had;
			if ( limen::vfs::exists( commonFile ) && had.open( commonFile ) ) for ( const auto& entry : had.entries() ) {
				limen::stl::vector<uint8_t> bytes;
				if ( had.read( entry, bytes ) ) writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags ); // (what this export wrote stays)
			}
			if ( !limen::pack::replace( commonFile, writer ) ) { lines.insert( lines.begin(), FMT_FORMAT( "{} could not be written", commonFile ) ); continue; }
			limen::pack::mountCommon( folder );
			lines.emplace_back( FMT_FORMAT( "  into {}: {} file(s) of {} it reads ({} entries written, {} kept)", commonFile, common.files, folder, written, writer.size() - written ) );
		}

		limen::pack::Manifest manifest;
		manifest.name = name;
		manifest.scene = files.front(); // its file in its folder, where the pack is read as it is loaded
		std::sort( needed.begin(), needed.end() );
		manifest.addons = needed;
		for ( const auto& [ folder, common ] : commons ) manifest.commons.emplace_back( folder );
		for ( const auto& addon : needed ) {
			const auto& files = neededFor[addon];
			limen::stl::string some;
			for ( size_t i = 0; i < files.size() && i < 3; ++i ) some += ( i ? ", " : "" ) + files[i];
			lines.emplace_back( FMT_FORMAT( "  needs the add-on {}: {} file(s) read through it ({}{})", addon, files.size(), some, files.size() > 3 ? ", ..." : "" ) );
		}
		if ( embedded ) manifest.root = "graph.json";
		if ( packed ) {
			const auto bytes = limen::pack::bytesOf( manifest );
			put( "pack.json", bytes.data(), bytes.size(), limen::pack::Format::NATIVE );
			limen::vfs::unmount( collecting );
			if ( !limen::pack::replace( file, collector->writer ) ) lines.insert( lines.begin(), FMT_FORMAT( "{} could not be written", file ) );
		} else {
			const auto text = limen::pack::jsonOf( manifest );
			put( "pack.json", text.data(), text.size(), limen::pack::Format::JSON );
		}
		lines.insert( lines.begin(), FMT_FORMAT( "{}: {} scene files{}, {} models, {} other files{}", file, count, embedded ? ", its map" : "", models, others, everything ? "" : " written to data/" ) );
		limen::stl::string result;
		for ( const auto& line : lines ) result += ( result.empty() ? "" : "\n" ) + line;
		return result;
	}
	// exports the selection as a prefab, entities/prefabs/<name>.pack, added like any prefab (`editor add`): its current description (its
	// file entry, an added one's, or its file's, with its edits and its children in that file), without its placement; references stay valid since a
	// description's names are absolute; its models are exported as Export does, each its own file beside its source, referenced, not embedded
	limen::stl::string exportPrefab( limen::stl::string folder ) {
		if ( !folder.empty() && folder.back() != '/' ) folder += '/';
		auto* chosen = ::selection();
		auto& scene = limen::scene::current();
		if ( !chosen || chosen == &scene || chosen == ::cameraEntity || chosen == &scene.getPlayer() ) return "nothing to export: select what is to be a prefab";
		limen::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( *chosen, owner, index ) ) return FMT_FORMAT( "{} is not exported: it is a node of its graph", chosen->name() );
		const auto key = ::keyOf( *chosen );
		const auto* origin = limen::description::originOf( *chosen );
		limen::description::Description prefab;
		limen::stl::string from, inFile;
		limen::stl::vector<limen::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, inFile, at ) ) {
			// a file entity, added ones too: its entry, with its descendants in that file as the prefab's entities, direct children parented to the prefab
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not exported: it is of its instance's prefab (export the instance)", chosen->name() );
			prefab = *origin->description;
			prefab.parent = {};
			if ( const auto* file = limen::description::load( inFile ) ) {
				limen::stl::vector<limen::description::Id> under = { origin->description->id };
				for ( size_t n = 0; n < under.size(); ++n ) for ( const auto& e : file->entities ) {
					if ( e.parent != under[n] ) continue;
					auto& copy = prefab.entities.emplace_back( e );
					if ( n == 0 ) copy.parent = {};
					under.emplace_back( e.id );
				}
				std::stable_sort( prefab.entities.begin(), prefab.entities.end(), []( const limen::description::Description& a, const limen::description::Description& b ) { return a.id < b.id; } );
			}
			if ( origin->scope.empty() ) from = inFile;
		} else {
			from = ::sourceOf( *chosen );
			const auto* fileDescription = from.empty() ? NULL : limen::description::load( from );
			if ( !fileDescription ) return FMT_FORMAT( "{} is not exported: it has no file (made by the game)", chosen->name() );
			prefab = *fileDescription;
		}
		prefab.id = {};
		// its edits, from the live values, scripts' and its nodes' included
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::putProperties( prefab, *chosen, it->second.sets() ); ::putProperties( prefab, *chosen, it->second.reset, false ); }
		::putNodeEdits( prefab, *chosen );
		prefab.transformSet = 0; // placed where it is added
		prefab.anchor = "";
		// its models, each a file of its own
		const auto exporter = ::sceneExporter();
		const auto graph = limen::graph::descriptionOf( *chosen );
		limen::stl::vector<limen::stl::string> models;
		if ( limen::graph::instanceOf( *chosen ) ) for ( const auto& source : limen::graph::sourcesOf( *chosen ) ) {
			const auto to = limen::graph::exportFrom( source, graph, exporter );
			models.emplace_back( to.empty() ? FMT_FORMAT( "{} (not exported)", source ) : to );
		}
		// the prefab: one pack whose root is the description
		auto stem = ::stemOf( from.empty() ? chosen->name() : from );
		const auto name = !prefab.name.empty() ? prefab.name : chosen->name();
		if ( !name.empty() ) { stem = name; for ( auto& c : stem ) c = std::isalnum( (unsigned char) c ) || c == '-' ? (char) std::tolower( (unsigned char) c ) : '_'; }
		limen::pack::Writer writer;
		const auto file = folder + stem + LIMEN_PACK_SUFFIX;
		prefab.source = file + "/" + stem + ".json"; // its children resolve relative to this
		writer.add( stem + ".json", limen::description::toStream( prefab ), limen::pack::Format::NATIVE, limen::pack::Compression::NONE, "", limen::pack::flags::PREFAB );
		limen::pack::Manifest manifest;
		manifest.name = name;
		manifest.root = stem + ".json";
		writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
		limen::io::mkdir( folder );
		if ( !writer.write( file ) ) return FMT_FORMAT( "{} could not be written", file );
		limen::stl::string out = FMT_FORMAT( "{} exported as {} (add it with `editor add {}`)", chosen->name(), file, file );
		for ( const auto& m : models ) out += "\n  " + m;
		return out;
	}
	void syncExport() {
		::tableRows( ::exportRows, "export.settings", "exporter.", { "exporter.pack", "exporter.everything" } );
		if ( auto* p = ::widget<limen::gui::Label>( "export.result" ) ) p->text = ::exportResult;
		if ( auto* p = ::widget( "export.go" ) ) p->enabled = !::exportPending;
		// runs a frame after the request so "exporting..." is drawn first
		if ( ::exportPending ) {
			if ( ::exportResult == "exporting..." ) { ::exportResult = ::exportPending == 2 ? ::exportPrefab() : ::exportScene(); ::exportPending = 0; }
			else ::exportResult = "exporting...";
		}
	}
}
#endif
