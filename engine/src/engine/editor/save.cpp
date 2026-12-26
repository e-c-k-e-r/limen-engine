#include "common.h"

#if LIMEN_USE_IMGUI
// saving: edits written back into the scene files they came from
namespace limen::editor::internal {
	Target targetOf( const Key& key, limen::Object* entity ) {
		Target target;
		if ( key.id.empty() ) { target.why = "it has no ID (made by the game or a script: changed here, not saved)"; return target; }
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) {
			// a file entity: its entry; else its own file
			if ( ::entryOf( key.id, target.file, target.at ) ) return target;
			const auto own = entity ? ::sourceOf( *entity ) : limen::stl::string();
			target.file = own.empty() ? key.id : own;
			return target;
		}
		target.name = place.root ? limen::graph::nameOf( limen::graph::modelOf( *place.root ), place.index ) : place.nodes.back();
		// where its topmost root is written: a file entity, or a whole file (its own, whatever its ID: a file under a node is file@node)
		const auto top = limen::description::idOf( *place.top );
		if ( top.empty() ) { target.why = "its graph has no file"; return target; }
		if ( !::entryOf( top, target.file, target.at ) ) target.file = ::sourceOf( *place.top );
		target.nodes = place.nodes;
		return target;
	}
	// puts an entity's current property values into a description, or removes them with `include` false
	// struct tables' properties go in as codec bytes; a script's, which only `pending` can hold, as JSON
	void putProperties( limen::description::Description& into, limen::Object& entity, const limen::stl::vector<limen::stl::string>& names, bool include ) {
		ext::json::Value pending;
		bool scripts = false;
		for ( const auto& name : names ) {
			const auto bound = limen::property::find( entity, name );
			if ( const auto* path = limen::description::path( name ) ) {
				if ( !include ) limen::description::erase( into.values, path->hash );
				else if ( bound.property ) limen::description::put( into.values, *path, bound.property->in( bound.object ) );
				continue;
			}
			if ( !bound.property ) continue;
			if ( !scripts ) {
				scripts = true;
				limen::stl::reader r( into.pending.data(), into.pending.size() );
				if ( !into.pending.empty() ) limen::property::bytes::get( r, pending );
				if ( !ext::json::isObject( pending ) ) pending = ext::json::object();
			}
			if ( !include ) { limen::property::erase( pending, bound.property->name ); continue; }
			ext::json::Value* at = &pending;
			for ( const auto& key : bound.property->path ) { if ( !ext::json::isObject( *at ) ) *at = ext::json::object(); at = &(*at)[key]; }
			*at = limen::property::write( *bound.property, bound.object );
		}
		if ( !scripts ) return;
		into.pending.clear();
		if ( pending.empty() ) return;
		limen::stl::writer w( into.pending );
		limen::property::bytes::put( w, pending );
	}
	// an entity's edits into the description it is written in: each changed transform part (all of them, made absolute, over an offset), each set property, each reset removed
	void writeEdits( limen::description::Description& into, limen::Object& entity, const Edits& edit ) {
		using Description = limen::description::Description;
		if ( edit.moved && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			const bool moved = transform.position != edit.transform.position, turned = transform.orientation != edit.transform.orientation, sized = transform.scale != edit.transform.scale;
			const bool outright = ( moved || turned || sized ) && ( into.transformSet & Description::OFFSET );
			if ( outright ) into.transformSet &= (uint8_t) ~Description::OFFSET;
			if ( outright || moved ) { into.transform.position = transform.position; into.transformSet |= Description::POSITION; }
			if ( outright || turned ) { into.transform.orientation = transform.orientation; into.transformSet |= Description::ORIENTATION; }
			if ( outright || sized ) { into.transform.scale = transform.scale; into.transformSet |= Description::SCALE; }
		}
		::putProperties( into, entity, edit.sets() );
		::putProperties( into, entity, edit.reset, false );
	}
	// the difference between a node's delta at its first edit and now, into its file's delta: changed or removed values, changed transform parts (all of them over
	// an offset), flags, and child deltas
	void writeDelta( limen::description::Description& into, const limen::description::Description* first, const limen::description::Description* current ) {
		using Description = limen::description::Description;
		static const Description none;
		const auto& a = first ? *first : none;
		const auto& b = current ? *current : none;
		limen::description::Value other;
		for ( const auto& value : limen::description::valuesOf( b.values ) ) {
			if ( limen::description::find( a.values, value.hash, other ) && other.mask == value.mask && other.size == value.size && std::equal( value.data, value.data + value.size, other.data ) ) continue;
			limen::description::put( into.values, value );
		}
		for ( const auto& value : limen::description::valuesOf( a.values ) ) if ( !limen::description::find( b.values, value.hash, other ) ) limen::description::erase( into.values, value.hash );
		// scripts' keys, by key: changed and added ones set, removed ones erased
		if ( a.pending != b.pending ) {
			const auto keysOf = []( const limen::stl::vector<uint8_t>& bytes ) { ext::json::Value keys; if ( !bytes.empty() ) { limen::stl::reader r( bytes.data(), bytes.size() ); limen::property::bytes::get( r, keys ); } return ext::json::isObject( keys ) ? keys : ext::json::Value( ext::json::object() ); };
			const auto before = keysOf( a.pending ), after = keysOf( b.pending );
			auto keys = keysOf( into.pending );
			for ( const auto& [ key, value ] : after.items() ) if ( !before.contains( key ) || before[key] != value ) keys[key] = value;
			for ( const auto& [ key, value ] : before.items() ) if ( !after.contains( key ) && keys.contains( key ) ) keys.erase( key );
			into.pending.clear();
			if ( !keys.empty() ) { limen::stl::writer w( into.pending ); limen::property::bytes::put( w, keys ); }
		}
		constexpr uint8_t PARTS = Description::POSITION | Description::ORIENTATION | Description::SCALE, FLAGS = Description::REFERENCE | Description::OFFSET | Description::REORIENT;
		const uint8_t both = a.transformSet & b.transformSet;
		uint8_t parts = ( a.transformSet ^ b.transformSet ) & PARTS;
		if ( ( both & Description::POSITION ) && a.transform.position != b.transform.position ) parts |= Description::POSITION;
		if ( ( both & Description::ORIENTATION ) && a.transform.orientation != b.transform.orientation ) parts |= Description::ORIENTATION;
		if ( ( both & Description::SCALE ) && a.transform.scale != b.transform.scale ) parts |= Description::SCALE;
		const bool flags = ( a.transformSet & FLAGS ) != ( b.transformSet & FLAGS );
		if ( parts && ( into.transformSet & Description::OFFSET ) && !( b.transformSet & Description::OFFSET ) ) parts |= b.transformSet & PARTS; // the file's offset becomes absolute
		if ( parts || flags ) into.transformSet = (uint8_t) ( ( into.transformSet & ~FLAGS ) | ( b.transformSet & FLAGS ) );
		if ( parts & Description::POSITION ) into.transform.position = b.transform.position;
		if ( parts & Description::ORIENTATION ) into.transform.orientation = b.transform.orientation;
		if ( parts & Description::SCALE ) into.transform.scale = b.transform.scale;
		into.transformSet = (uint8_t) ( ( into.transformSet & ~parts ) | ( b.transformSet & parts ) );
		if ( a.anchor != b.anchor ) into.anchor = b.anchor;
		if ( a.name != b.name ) into.name = b.name;
		for ( const uint8_t bits : { (uint8_t) ( Description::IGNORE_SET | Description::IGNORE ), (uint8_t) ( Description::STATIC_SET | Description::STATIC ) } ) if ( ( a.flags & bits ) != ( b.flags & bits ) ) into.flags = (uint8_t) ( ( into.flags & ~bits ) | ( b.flags & bits ) );
		const auto byId = []( const Description& x, const Description& y ) { return x.id < y.id; };
		for ( const auto& delta : b.deltas ) {
			const auto* before = a.delta( delta.id );
			if ( before && ::deltaBytesOf( *before ) == ::deltaBytesOf( delta ) ) continue;
			auto it = std::find_if( into.deltas.begin(), into.deltas.end(), [&]( const Description& d ) { return d.id == delta.id; } );
			if ( it == into.deltas.end() ) { Description entry; entry.id = delta.id; it = into.deltas.insert( std::upper_bound( into.deltas.begin(), into.deltas.end(), entry, byId ), std::move( entry ) ); }
			::writeDelta( *it, before, &delta );
		}
		for ( const auto& delta : a.deltas ) if ( !b.delta( delta.id ) ) std::erase_if( into.deltas, [&]( const Description& d ) { return d.id == delta.id; } );
	}
	bool isEmpty( const limen::description::Description& d ) {
		return d.name.empty() && d.type.empty() && d.source.empty() && !d.parent.valid() && d.prefabs.empty() && d.behaviors.empty() && d.values.empty() && !d.transformSet && d.anchor.empty() && !d.flags
			&& d.assets.empty() && d.children.empty() && d.deltas.empty() && d.entities.empty() && d.pending.empty() && !d.nextId;
	}
	// removes empty entries on the path to a target, bottom up, such as one emptied by a reset; never the file's top-level entity
	void pruneEmpty( limen::description::Description& d, const Target& t, size_t n = 0 ) {
		if ( n >= t.at.size() + t.nodes.size() ) return;
		const bool entity = n < t.at.size();
		auto& list = entity ? d.entities : d.deltas;
		const auto key = limen::description::Id::of( entity ? t.at[n] : t.nodes[n - t.at.size()] );
		const auto it = std::find_if( list.begin(), list.end(), [&]( const limen::description::Description& e ) { return e.id == key; } );
		if ( it == list.end() ) return;
		::pruneEmpty( *it, t, n + 1 );
		if ( !( entity && n == 0 ) && ::isEmpty( *it ) ) list.erase( it );
	}
	// puts a root's node edits into a description of it, as a save writes them
	// each edited node under a root (nested ones too): its delta's difference from as loaded, into the description's node deltas by node ID
	void putNodeEdits( limen::description::Description& into, limen::Object& root ) {
		for ( const auto& [ key, edit ] : ::edits ) {
			if ( key.id.empty() ) continue;
			const auto place = ::placeOf( key );
			if ( place.top != &root ) continue;
			Target t;
			t.nodes = place.nodes;
			auto* entry = ::entryIn( into, t, true );
			if ( !entry ) continue;
			const auto now = ::deltaOf( place );
			::writeDelta( *entry, edit.delta.get(), now.get() );
			::pruneEmpty( into, t );
		}
	}
	// lays out toJson's output like the file's parsed `text`, relative to `folder`: imports and assets in the text's order and spelling, system keys in a `system`
	// block unless the text has them at its root, an axis-angle turn where the text uses one, new paths as ./x under the folder; recurses into entities and node deltas
	// false when the metadata is a separate file, which can't be patched
	bool shapeLike( ext::json::Value& json, const ext::json::Value& text, const limen::stl::string& folder ) {
		static const ext::json::Value none;
		const auto member = []( const ext::json::Value& j, const char* key ) -> const ext::json::Value& { return ext::json::isObject( j ) && j.contains( key ) ? j[key] : none; };
		const auto without = []( ext::json::Value& j, const char* key ) { if ( ext::json::isObject( j ) && j.contains( key ) ) j.erase( key ); };
		if ( !ext::json::isObject( json ) ) return true;
		if ( member( text, "metadata" ).is<limen::stl::string>() ) return false;
		const auto from = [&]( const limen::stl::string& uri ) { return !folder.empty() && uri.size() > folder.size() && uri.starts_with( folder ) ? "./" + uri.substr( folder.size() ) : uri; };
		// imports, resolved as the loader does: a pack by its root
		{
			const auto imported = [&]( const ext::json::Value& name ) {
				auto uri = limen::io::resolveURI( name.as<limen::stl::string>( "" ), folder );
				if ( limen::string::lowercase( limen::io::extension( uri, -1 ) ) == LIMEN_PACK_EXTENSION ) if ( const auto root = limen::pack::rootOf( uri ); !root.empty() ) uri = root;
				return uri;
			};
			limen::stl::vector<limen::stl::string> textImports, jsonImports;
			for ( const char* key : { "import", "include" } ) if ( member( text, key ).is<limen::stl::string>() ) textImports.emplace_back( imported( text[key] ) );
			for ( const char* key : { "imports", "includes" } ) for ( const auto& name : member( text, key ) ) if ( name.is<limen::stl::string>() ) textImports.emplace_back( imported( name ) );
			for ( const auto& name : member( json, "imports" ) ) jsonImports.emplace_back( name.as<limen::stl::string>( "" ) );
			if ( jsonImports == textImports ) {
				without( json, "imports" );
				for ( const char* key : { "import", "include", "imports", "includes" } ) if ( !ext::json::isNull( member( text, key ) ) ) json[key] = text[key];
			} else if ( json.contains( "imports" ) ) for ( auto& name : json["imports"] ) name = from( name.as<limen::stl::string>( "" ) );
		}
		// assets: those the text has keep its spelling and place; new ones follow their predecessor
		if ( ext::json::isArray( member( json, "assets" ) ) ) {
			const auto mine = json["assets"];
			limen::stl::vector<ext::json::Value> items( mine.size() );
			limen::stl::vector<int64_t> where( mine.size(), -1 );
			int64_t index = 0;
			for ( const auto& item : member( text, "assets" ) ) {
				const auto& name = ext::json::isObject( item ) ? member( item, "filename" ) : item;
				const int64_t at = index++;
				if ( !name.is<limen::stl::string>() ) continue;
				const auto uri = limen::io::resolveURI( name.as<limen::stl::string>(), folder );
				for ( size_t i = 0; i < mine.size(); ++i ) {
					if ( where[i] >= 0 || member( mine[i], "filename" ).as<limen::stl::string>( "" ) != uri ) continue;
					auto entry = mine[i];
					entry["filename"] = name;
					const bool alone = !ext::json::isObject( item ) && entry.size() == 1;
					items[i] = alone || limen::editor::dump( entry ) == limen::editor::dump( item ) ? item : entry;
					where[i] = at;
					break;
				}
			}
			limen::stl::vector<std::tuple<int64_t, int, size_t>> order; // text index or predecessor's, then new-after-old, then own index
			int64_t after = -1;
			for ( size_t i = 0; i < mine.size(); ++i ) {
				if ( where[i] >= 0 ) { order.emplace_back( after = where[i], 0, i ); continue; }
				items[i] = mine[i];
				items[i]["filename"] = from( member( mine[i], "filename" ).as<limen::stl::string>( "" ) );
				order.emplace_back( after, 1, i );
			}
			std::sort( order.begin(), order.end() );
			ext::json::Value out = ext::json::array();
			for ( const auto& [ at, added, i ] : order ) out.emplace_back( items[i] );
			json["assets"] = out;
		}
		// system keys
		limen::stl::vector<limen::stl::string> system;
		for ( const auto& [ key, value ] : std::as_const( json ).items() ) if ( !limen::description::isField( key ) && ext::json::isNull( member( text, key.c_str() ) ) ) system.emplace_back( key );
		for ( const auto& key : system ) { json["system"][key] = json[key]; without( json, key.c_str() ); }
		// axis-angle rotation
		if ( ext::json::isObject( member( member( text, "transform" ), "rotation" ) ) && !ext::json::isNull( member( member( json, "transform" ), "orientation" ) ) ) {
			auto& transform = json["transform"];
			const auto q = limen::vector::decode( transform["orientation"], pod::Quaternion<>{} );
			const float angle = 2.0f * std::acos( std::clamp( (float) q.w, -1.0f, 1.0f ) );
			const float s = std::sqrt( std::max( 0.0f, 1.0f - (float) ( q.w * q.w ) ) );
			ext::json::Value rotation;
			rotation["axis"] = limen::vector::encode( s > 1.0e-5f ? pod::Vector3f{ q.x / s, q.y / s, q.z / s } : pod::Vector3f{ 0, 1, 0 } );
			rotation["angle"] = angle;
			transform["rotation"] = rotation;
			without( transform, "orientation" );
		}
		bool ok = true;
		if ( ext::json::isObject( member( json, "entities" ) ) ) for ( auto&& [ key, entity ] : json["entities"].items() ) ok = ::shapeLike( entity, member( member( text, "entities" ), key.c_str() ), folder ) && ok;
		const auto& nodes = member( member( member( text, "metadata" ), "graph" ), "nodes" );
		if ( ext::json::isObject( member( member( member( json, "metadata" ), "graph" ), "nodes" ) ) ) for ( auto&& [ key, node ] : json["metadata"]["graph"]["nodes"].items() ) ok = ::shapeLike( node, member( nodes, key.c_str() ), folder ) && ok;
		return ok;
	}
	// the pack the scene was loaded from, which saves write into; "" if none
	limen::stl::string packOf() {
		auto& scene = limen::scene::current();
		return scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().mount.pack : limen::stl::string();
	}
	// a file's path inside the scene's pack, read as the pack, as the scene's folder it holds the files of, or as data/ lays out what else it holds (another
	// scene's files it reads); "" if outside it
	limen::stl::string inPack( const limen::stl::string& file ) {
		auto& scene = limen::scene::current();
		if ( !scene.hasComponent<limen::SceneBehavior::State>() ) return "";
		const auto& mount = scene.getComponent<limen::SceneBehavior::State>().mount;
		if ( mount.pack.empty() ) return "";
		if ( file.starts_with( mount.pack + "/" ) ) return file.substr( mount.pack.size() + 1 );
		if ( !mount.folder.empty() && file.starts_with( mount.folder ) ) return file.substr( mount.folder.size() );
		const auto layout = limen::vfs::layoutOf( file );
		const auto reader = layout.empty() ? NULL : limen::pack::containerOf( mount.pack );
		return reader && reader->find( layout ) ? layout : limen::stl::string();
	}
	// what a save writes: the scene's pack, when it is read from one (its home for edits: no file outside it), else a file on disk
	bool writable( const limen::stl::string& file ) { return !::inPack( file ).empty() || ( ::packOf().empty() && limen::vfs::isPhysical( file ) ); }
	// one file in a save: its description before and after, its JSON text, and what counts as saved once it is written: edit keys, added and removed IDs, report lines
	struct FileWrite {
		limen::description::Description before, after;
		limen::stl::string text;
		bool created = false, changed = false;
		limen::stl::vector<Key> keys;
		limen::stl::vector<limen::stl::string> added, removed, lines;
	};
	// writes the changes into their files: each file's cached description is copied and edited typed (properties, node deltas, added and removed entries, ignore
	// flags), then written as bytes or, for JSON, patched into its text so comments and layout survive; returns a report, including what couldn't be saved
	// with `into`, nothing is written or marked saved; the would-be files go there instead, for exporting the scene
	limen::stl::string save( limen::stl::unordered_map<limen::stl::string, Unsaved>* into ) {
		using Description = limen::description::Description;
		limen::stl::unordered_map<limen::stl::string, FileWrite> files;
		limen::stl::vector<limen::stl::string> report;
		limen::stl::vector<Key> saved;
		struct Redirect { size_t uid; limen::stl::string from, to; };
		limen::stl::vector<Redirect> redirected; // template entities whose edits went into a scene-own file: made from that file
		auto& scene = limen::scene::current();
		// NULL when it can't be written or isn't a description
		const auto fileOf = [&]( const limen::stl::string& file ) -> FileWrite* {
			if ( const auto it = files.find( file ); it != files.end() ) return &it->second;
			const auto* now = ::writable( file ) ? limen::description::load( file ) : NULL;
			if ( !now ) return NULL;
			auto& w = files[file];
			w.before = *now;
			w.after = *now;
			return &w;
		};
		const auto whyNot = []( const Target& t ) { return t.file.empty() ? ( t.why.empty() ? limen::stl::string( "nothing lists it" ) : t.why ) : t.file + ( ::writable( t.file ) ? " is not a description" : " can't be written" ); };
		// adds by ID: a new file entity gets an entry from its description at its current place (edits are written over it below) and bumps the file's next ID;
		// one removed after a save and put back loses its ignore flag, with entries left empty pruned; a child file is listed again
		for ( const auto& [ id, r ] : ::added ) {
			const auto& t = r.target;
			auto* entity = r.node ? NULL : ::entityOf( { id } );
			const auto name = r.node ? t.name : entity ? entity->name() : r.description ? id : r.child.file;
			const bool own = r.description && !r.node && t.at.size() == 1;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			if ( !w ) { report.emplace_back( FMT_FORMAT( "{}: {} not saved, {}", name, own ? "its add" : "putting it back", whyNot( t ) ) ); continue; }
			const bool entry = own && !::entryIn( w->after, t, false );
			if ( entry ) {
				auto description = *r.description;
				description.id = limen::description::Id::of( t.at.front() );
				if ( entity && entity->hasComponent<pod::Transform<>>() ) {
					const auto& transform = entity->getComponent<pod::Transform<>>();
					description.transform.position = transform.position;
					description.transform.orientation = transform.orientation;
					description.transform.scale = transform.scale;
					description.transformSet = (uint8_t) ( ( description.transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION | Description::SCALE );
				}
				auto& entities = w->after.entities;
				entities.insert( std::upper_bound( entities.begin(), entities.end(), description, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( description ) );
				w->after.nextId = std::max( w->after.nextId, ::highestIdIn( t.file ) + 1 );
			} else if ( r.node || r.description ) {
				if ( auto* left = ::entryIn( w->after, t, false ) ) { left->flags &= (uint8_t) ~( Description::IGNORE_SET | Description::IGNORE ); ::pruneEmpty( w->after, t ); }
			} else if ( std::none_of( w->after.children.begin(), w->after.children.end(), [&]( const limen::description::Child& c ) { return c.file == r.child.file; } ) ) w->after.children.emplace_back( r.child );
			w->added.emplace_back( id );
			w->lines.emplace_back( entry ? FMT_FORMAT( "added {} to {} as {}", name, t.file, t.at.front() ) : FMT_FORMAT( "put {} back in {}", name, t.file ) );
		}
		// removals by ID, after the adds (a node taken out of an entity added since): a file's own entity loses its entry, a child file its listing; a graph
		// node or prefab entity gets the ignore flag
		limen::stl::vector<limen::stl::string> unlisted; // child files no listing has: removed here with nowhere to write it
		for ( const auto& [ id, r ] : ::removed ) {
			const auto& t = r.target;
			const auto name = r.node ? t.name : r.description ? id : r.child.file;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			bool ok = w != NULL;
			if ( ok && !r.node && !r.description ) ok = std::erase_if( w->after.children, [&]( const limen::description::Child& c ) { return c.file == r.child.file; } ) > 0;
			else if ( ok && !r.node && t.at.size() == 1 ) ok = std::erase_if( w->after.entities, [&]( const Description& e ) { return e.id == limen::description::Id::of( t.at.front() ); } ) > 0;
			else if ( ok ) { auto* entry = ::entryIn( w->after, t, true ); ok = entry != NULL; if ( entry ) entry->flags |= Description::IGNORE_SET | Description::IGNORE; }
			if ( !ok ) {
				report.emplace_back( FMT_FORMAT( "{}: its taking out not saved, {}", name, w ? t.file + " does not say it" : whyNot( t ) ) );
				if ( !r.node && !r.description ) unlisted.emplace_back( id );
				continue;
			}
			w->removed.emplace_back( id );
			w->lines.emplace_back( FMT_FORMAT( "took {} out of {}", name, t.file ) );
		}
		// the scene's own files are those in its folder
		const auto sceneFile = scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string( "" );
		const auto sceneFolder = ::directoryOf( sceneFile );
		const auto inScene = [&]( const limen::stl::string& file ) {
			if ( sceneFolder.empty() ) return true; // nowhere else to put it
			return limen::io::normalize( limen::vfs::resolveBase( file ) ).starts_with( limen::io::normalize( limen::vfs::resolveBase( sceneFolder ) ) );
		};
		for ( auto& [ key, edit ] : ::edits ) {
			// a node saves from its delta, whether its region is loaded or not
			const auto place = ::placeOf( key );
			auto* entity = place.isNode() ? NULL : place.entity;
			if ( !place.isNode() && !entity ) { saved.emplace_back( key ); continue; } // gone
			auto target = ::targetOf( key, entity );
			const auto name = entity ? entity->name() : target.name;
			if ( target.file.empty() ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, target.why ) ); continue; }
			// a shared template (entities/player.json): its edits go into a scene-local file that imports it, under its name unless that is taken, and the
			// scene lists that instead; the world spawns the scene's own player.json
			if ( entity && !inScene( target.file ) ) {
				const auto from = target.file;
				const auto importsIt = [&]( const limen::stl::string& file ) {
					const auto* d = limen::description::load( file );
					return d && std::any_of( d->prefabs.begin(), d->prefabs.end(), [&]( const limen::description::Description* prefab ) { return prefab && prefab->source == from; } );
				};
				// only when the scene can substitute it: listed by a scene file, or the player; a script or graph spawns from the template again regardless
				limen::description::Child listedAs;
				const auto listing = ::listingOf( *entity, &listedAs );
				const bool player = (limen::Entity*) entity == &scene.getPlayer();
				if ( !player && ( listing.empty() || !inScene( listing ) ) ) {
					report.emplace_back( FMT_FORMAT( "{}: not saved, it is made from {} by {}", entity->name(), from, listing.empty() ? limen::stl::string( "a script or a graph" ) : listing + " (not the scene's)" ) );
					continue;
				}
				limen::stl::string own = sceneFolder + limen::io::filename( from );
				if ( !files.count( own ) && limen::vfs::exists( own ) && !importsIt( own ) ) own = ::unusedFile( sceneFolder, ::stemOf( from ) );
				if ( own.empty() ) { report.emplace_back( FMT_FORMAT( "{}: not saved, no name for it in {}", entity->name(), sceneFolder ) ); continue; }
				if ( !files.count( own ) && !limen::vfs::exists( own ) ) {
					// a new file importing the template
					auto& ownFile = files[own];
					ext::json::Value quoted, json; quoted = from;
					ownFile.text = "{\n\t\"import\": " + limen::editor::dump( quoted ) + "\n}\n";
					ownFile.created = true;
					ownFile.before = limen::description::fromJson( ext::json::decode( json, ownFile.text ), own );
					ownFile.after = ownFile.before;
					ownFile.lines.emplace_back( FMT_FORMAT( "made {}, {} with what was changed of it", own, from ) );
				}
				// the listing swaps the template for it
				if ( auto* lister = !listing.empty() && inScene( listing ) ? fileOf( listing ) : NULL ) {
					auto& children = lister->after.children;
					if ( const auto it = std::find_if( children.begin(), children.end(), [&]( const limen::description::Child& c ) { return c.file == from; } ); it != children.end() ) {
						it->file = own;
						lister->lines.emplace_back( FMT_FORMAT( "{} lists {} instead of {}", listing, own, from ) );
					}
				}
				if ( !into ) redirected.push_back( { entity->uid(), key.id, own } ); // made from it once written
				target.file = own;
				target.at.clear();
			}
			auto* w = fileOf( target.file );
			if ( !w ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, whyNot( target ) ) ); continue; }
			auto* entry = ::entryIn( w->after, target, true );
			if ( !entry ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {} does not say it", name, target.file ) ); continue; }
			if ( entity ) ::writeEdits( *entry, *entity, edit );
			else { const auto now = ::deltaOf( key ); ::writeDelta( *entry, edit.delta.get(), now.get() ); ::pruneEmpty( w->after, target ); } // a node, from its delta, loaded or not
			w->keys.emplace_back( key );
		}
		// unchanged files are skipped; JSON text is patched with the JSON diff, laid out like the file; a native description is written as bytes
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> wrong; // file -> why it is not written
		for ( auto& [ file, w ] : files ) {
			w.changed = w.created || limen::description::toStream( w.after ) != limen::description::toStream( w.before );
			if ( !w.changed || limen::vfs::format( file ) == "native" ) continue;
			if ( !w.created ) {
				limen::stl::vector<uint8_t> bytes;
				if ( !limen::vfs::read( file, bytes ) ) { wrong[file] = "it cannot be read"; continue; }
				w.text.assign( bytes.begin(), bytes.end() );
			}
			ext::json::Value text;
			ext::json::decode( text, w.text );
			const auto folder = limen::io::directory( file );
			auto before = limen::description::toJson( w.before ), after = limen::description::toJson( w.after );
			if ( !::shapeLike( before, text, folder ) || !::shapeLike( after, text, folder ) ) wrong[file] = "its metadata is a file of its own";
			else if ( !limen::editor::patchChanges( w.text, before, after ) ) wrong[file] = "it is not what was expected";
		}
		for ( const auto& [ file, w ] : files ) {
			if ( const auto it = wrong.find( file ); it != wrong.end() ) report.emplace_back( FMT_FORMAT( "{}: not saved, {}", file, it->second ) );
			else report.insert( report.end(), w.lines.begin(), w.lines.end() );
		}
		// the mapper's map as bytes, while the map is in the scene; a map file written by an undone add is deleted
		const bool mapped = ::findMap() != NULL;
		const bool mapping = mapped && ::mapper.unsaved && !::mapper.file.empty();
		limen::stl::vector<const Change*> unmapped;
		if ( !mapped ) for ( const auto& change : ::redos ) if ( change.kind == Change::ADDED && !change.mapBytes.file.empty() && limen::vfs::exists( change.mapBytes.file ) ) unmapped.emplace_back( &change );
		limen::stl::vector<uint8_t> map;
		if ( mapping ) {
			map = ::bytesOf( ::mapper.geom );
			if ( !::writable( ::mapper.file ) ) report.emplace_back( FMT_FORMAT( "{}: not saved, it can't be written", ::mapper.file ) );
		}
		const bool mapWrites = mapping && ::writable( ::mapper.file );
		if ( into ) {
			for ( const auto& [ file, w ] : files ) if ( w.changed && !wrong.count( file ) ) ( *into )[file] = { limen::vfs::format( file ) == "native" ? limen::editor::dump( limen::description::toJson( w.after ) ) : w.text, std::make_shared<const limen::description::Description>( w.after ) };
			if ( mapWrites ) ( *into )[::mapper.file] = { limen::stl::string( map.begin(), map.end() ), NULL };
			limen::stl::string out;
			for ( auto& line : report ) out += ( out.empty() ? "" : "\n" ) + line;
			return out;
		}
		const auto pack = ::packOf();
		bool mapSaved = false;
		limen::stl::unordered_map<limen::stl::string, limen::pack::Put> packed; // by path in the scene's pack; descriptions as bytes
		limen::stl::unordered_set<limen::stl::string> done, inPacked; // files written or already current; the subset in the pack
		const auto write = [&]( const limen::stl::string& file, limen::stl::vector<uint8_t>&& bytes, limen::pack::Format format ) {
			if ( const auto in = ::inPack( file ); !in.empty() ) { packed[in] = { std::move( bytes ), format == limen::pack::Format::NATIVE ? format : limen::pack::nameOf( in ).format }; inPacked.insert( file ); return false; }
			if ( limen::vfs::write( file, bytes.data(), bytes.size() ) != bytes.size() ) { report.emplace_back( FMT_FORMAT( "{} could not be written", file ) ); return false; }
			report.emplace_back( FMT_FORMAT( "wrote {}", file ) );
			return true;
		};
		for ( auto& [ file, w ] : files ) {
			if ( wrong.count( file ) ) continue;
			const bool native = limen::vfs::format( file ) == "native";
			if ( !w.changed || write( file, native ? limen::description::toStream( w.after ) : limen::stl::vector<uint8_t>( w.text.begin(), w.text.end() ), native ? limen::pack::Format::NATIVE : limen::pack::Format::JSON ) ) done.insert( file );
		}
		if ( mapWrites ) mapSaved = write( ::mapper.file, limen::stl::vector<uint8_t>( map ), limen::pack::Format::JSON );
		if ( !packed.empty() ) {
			if ( !limen::pack::update( pack, packed ) ) report.emplace_back( FMT_FORMAT( "{} could not be written", pack ) );
			else {
				for ( auto& [ file, put ] : packed ) report.emplace_back( FMT_FORMAT( "wrote {} into {}", file, pack ) );
				done.insert( inPacked.begin(), inPacked.end() );
				mapSaved = mapSaved || ( mapWrites && !::inPack( ::mapper.file ).empty() );
			}
		}
		if ( mapSaved ) { ::mapper.saved = std::move( map ); ::mapper.unsaved = false; limen::geom::hold( ::mapper.file, NULL ); } // the file is current now
		for ( const auto* change : unmapped ) {
			if ( !limen::vfs::remove( change->mapBytes.file ) ) { report.emplace_back( FMT_FORMAT( "{} could not be taken off", change->mapBytes.file ) ); continue; }
			report.emplace_back( FMT_FORMAT( "took off {}", change->mapBytes.file ) );
			if ( change->mapBytes.file == ::mapper.file ) { ::mapper.saved = change->mapBytes.after; ::mapper.unsaved = ::bytesOf( ::mapper.geom ) != ::mapper.saved; } // a redo of the add writes it again
		}
		// a written file's changes count as saved; its cached description is dropped so it reloads, even when written within the second it was read
		for ( const auto& [ file, w ] : files ) {
			if ( !done.count( file ) ) continue;
			saved.insert( saved.end(), w.keys.begin(), w.keys.end() );
			for ( const auto& id : w.added ) ::added.erase( id );
			for ( const auto& id : w.removed ) ::removed.erase( id );
			if ( w.changed ) limen::description::forget( file );
		}
		for ( const auto& id : unlisted ) ::removed.erase( id );
		for ( const auto& key : saved ) ::edits.erase( key );
		// a redirected entity is its new file's: its description, its ID (the editor's state follows it), what its hot reload reads
		for ( const auto& r : redirected ) {
			auto* entity = done.count( r.to ) ? ::inScene( r.uid ) : NULL;
			const auto* now = entity ? limen::description::load( r.to ) : NULL;
			auto* origin = entity ? limen::description::originOf( *entity ) : NULL;
			if ( !now || !origin ) continue;
			origin->description = now;
			auto& system = entity->getComponent<limen::ObjectBehavior::State>().system;
			system.filename = r.to; // its root unchanged: its relative paths still resolve from the template's folder
			system.hotReload.mtime = limen::vfs::mtime( r.to ); // (limen::io::mtime keeps its last answer)
			::rekey( r.from, limen::description::idOf( *entity ) );
		}
		limen::stl::string out;
		for ( auto& line : report ) out += ( out.empty() ? "" : "\n" ) + line;
		return out.empty() ? "nothing to save" : out;
	}
}
#endif
