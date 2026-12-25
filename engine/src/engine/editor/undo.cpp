#include "common.h"

#if LIMEN_USE_IMGUI
// history (Ctrl+Z, Ctrl+Y), and adding, duplicating and deleting entities
namespace limen::editor::internal {
	void restructure( Change& change, bool back );
	limen::stl::unordered_map<Key, OnReturn> onReturn;
	limen::stl::unordered_map<limen::stl::string, Recipe> added, removed;
	// how many things a save would write: an edit of what has no ID (made by the game or a script) is never written
	size_t toSave() { return (size_t) std::count_if( ::edits.begin(), ::edits.end(), []( const auto& e ) { return !e.first.id.empty(); } ) + ::added.size() + ::removed.size() + ( ::mapper.unsaved ? 1 : 0 ); }
	limen::stl::vector<Change> undos, redos;
	Change pending;
	bool open = false;
	State stateOf( limen::Object& entity ) {
		State state;
		if ( entity.hasComponent<pod::Transform<>>() ) state.transform = entity.getComponent<pod::Transform<>>();
		state.held = limen::animator::holding( entity );
		return state;
	}
	bool same( const State& a, const State& b ) {
		return a.transform.position == b.transform.position && a.transform.orientation == b.transform.orientation && a.transform.scale == b.transform.scale && a.held == b.held;
	}
	void restore( limen::Object& entity, const State& state ) {
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			transform.position = state.transform.position; transform.orientation = state.transform.orientation; transform.scale = state.transform.scale;
		}
		if ( !state.held ) limen::animator::letGo( entity );
	}
	// whether its transform and changed properties are back to as loaded
	bool isAsLoaded( limen::Object& entity, const Edits& edit ) {
		const auto state = ::stateOf( entity );
		if ( state.held || !( state.transform.position == edit.transform.position && state.transform.orientation == edit.transform.orientation && state.transform.scale == edit.transform.scale ) ) return false;
		limen::stl::vector<uint8_t> bytes;
		for ( const auto& [ name, loaded ] : edit.loaded ) if ( !limen::property::pack( entity, name, bytes ) || bytes != loaded ) return false;
		return true;
	}
	// ends the change in progress, recording it if anything differs
	void commit() {
		if ( !::open ) return;
		::open = false;
		const auto place = ::placeOf( ::pending.key );
		auto* entity = place.entity; // may be the scene, which can hold a graph
		const bool node = place.isNode();
		if ( node ) ::pending.delta.after = ::deltaOf( place );
		auto& properties = ::pending.properties;
		if ( entity ) {
			::pending.after = ::stateOf( *entity );
			const auto it = ::edits.find( ::pending.key );
			for ( auto& s : properties ) {
				limen::property::pack( *entity, s.name, s.after );
				s.resetAfter = it != ::edits.end() && it->second.resets( s.name );
			}
		} else if ( node ) {
			// its region went away mid-change: only its delta is undone
			::pending.after = ::pending.before;
			properties.clear();
		} else return;
		properties.erase( std::remove_if( properties.begin(), properties.end(), []( const Swap& s ) { return s.before == s.after && s.resetBefore == s.resetAfter; } ), properties.end() ); // unchanged ones
		if ( ::same( ::pending.before, ::pending.after ) && properties.empty() && ::same( ::pending.delta.before, ::pending.delta.after ) ) return;
		::undos.emplace_back( std::move( ::pending ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// starts a change of an entity, from its state now or `before`
	void begin( limen::Object& entity, const State* before ) {
		const auto key = ::keyOf( entity );
		if ( ::open && ::pending.key == key ) return;
		::commit();
		::pending = {};
		::pending.key = key;
		::pending.before = before ? *before : ::stateOf( entity );
		::pending.delta.before = ::deltaOf( key );
		::open = true;
	}
	// the change in progress moves its entity
	void markMoving() { ::pending.moved = true; }
	// records a property's value (`before`) as it is about to be set: in the change in progress on its first set there, in the edits on its first since load
	void touchProperty( limen::Object& entity, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before ) {
		auto& edit = ::editsOf( entity );
		if ( std::none_of( ::pending.properties.begin(), ::pending.properties.end(), [&]( const Swap& s ) { return s.name == name; } ) ) ::pending.properties.push_back( { name, before, {}, edit.resets( name ) } );
		::keepLoaded( edit, name, before );
		edit.reset.erase( std::remove( edit.reset.begin(), edit.reset.end(), name ), edit.reset.end() );
		::queueRebuild( entity, name );
	}
	// undo or redo; the entity stays unsaved unless back to as loaded. A node whose region is away gets its delta changed, which it respawns with
	void step( bool back ) {
		::commit();
		auto& from = back ? ::undos : ::redos;
		auto& to = back ? ::redos : ::undos;
		if ( from.empty() ) return;
		auto change = std::move( from.back() );
		from.pop_back();
		if ( change.kind == Change::MAPPED ) { ::mapTo( change.mapBytes.file, back ? change.mapBytes.before : change.mapBytes.after ); to.emplace_back( std::move( change ) ); return; }
		if ( change.kind != Change::CHANGED ) { ::restructure( change, back ); to.emplace_back( std::move( change ) ); return; }
		const auto place = ::placeOf( change.key );
		const bool node = place.isNode();
		auto* entity = place.entity;
		if ( !entity && !node ) return; // deleted
		const bool first = !::edits.count( change.key );
		auto& edit = ::editsOf( change.key, entity );
		const auto& state = back ? change.after : change.before; // an away node's state as of this change
		if ( first && !entity ) edit.transform = state.transform;
		edit.moved = edit.moved || change.moved;
		limen::stl::vector<uint8_t> bytes;
		for ( const auto& s : change.properties ) {
			// the loaded value is the current one where nothing changed it yet; set values are written on save, reset ones removed
			::keepLoaded( edit, s.name, entity && limen::property::pack( *entity, s.name, bytes ) ? bytes : back ? s.after : s.before );
			edit.reset.erase( std::remove( edit.reset.begin(), edit.reset.end(), s.name ), edit.reset.end() );
			if ( back ? s.resetBefore : s.resetAfter ) edit.reset.emplace_back( s.name );
		}
		if ( node ) ::setDelta( change.key, back ? change.delta.before : change.delta.after );
		if ( entity ) {
			::restore( *entity, back ? change.before : change.after );
			for ( const auto& s : change.properties ) { limen::property::unpack( *entity, s.name, back ? s.before : s.after ); ::queueRebuild( *entity, s.name ); }
		} else if ( place.root && limen::graph::entityOf( *place.root, place.index ) && limen::graph::despawned( *place.root, place.index ) ) {
			auto& queued = ::onReturn[change.key];
			queued.root = place.root->uid();
			queued.index = place.index;
			if ( change.moved ) { queued.moved = true; queued.state = back ? change.before : change.after; }
			for ( const auto& s : change.properties ) {
				const auto& value = back ? s.before : s.after;
				const auto it = std::find_if( queued.properties.begin(), queued.properties.end(), [&]( const auto& p ) { return p.first == s.name; } );
				if ( it != queued.properties.end() ) it->second = value; else queued.properties.emplace_back( s.name, value );
			}
		}
		if ( ::savesNothing( change.key, entity, edit ) ) ::edits.erase( change.key );
		to.emplace_back( std::move( change ) );
	}
	// applies a detached node's queued undo or redo once its region put it back; one respawned meanwhile already has it from its delta
	void putBack() {
		for ( auto it = ::onReturn.begin(); it != ::onReturn.end(); ) {
			auto* root = ::inScene( it->second.root );
			auto* entity = root ? limen::graph::entityOf( *root, it->second.index ) : NULL;
			if ( entity && limen::graph::despawned( *root, it->second.index ) ) { ++it; continue; }
			if ( entity && ::under( *root, entity ) ) {
				if ( it->second.moved ) ::restore( *entity, it->second.state );
				for ( const auto& [ name, bytes ] : it->second.properties ) limen::property::unpack( *entity, name, bytes );
			}
			it = ::onReturn.erase( it );
		}
	}
	// a revert as an undoable change
	void revertChange( limen::Object& entity ) {
		auto it = ::edits.find( ::keyOf( entity ) );
		if ( it == ::edits.end() ) return;
		::begin( entity );
		limen::stl::vector<uint8_t> current;
		for ( const auto& [ name, loaded ] : it->second.loaded ) if ( limen::property::pack( entity, name, current ) ) ::pending.properties.push_back( { name, current, {}, it->second.resets( name ) } );
		::pending.moved = it->second.moved;
		::revert( entity );
		::commit();
	}

	// add, duplicate and delete: applied to the scene now, written to files on save, undoable
	limen::stl::string sceneFile() { auto& scene = limen::scene::current(); return scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string(); }
	limen::stl::string directoryOf( const limen::stl::string& file ) { const auto at = file.find_last_of( '/' ); return at == limen::stl::string::npos ? limen::stl::string() : file.substr( 0, at + 1 ); }
	limen::stl::string stemOf( const limen::stl::string& file ) {
		auto name = file.substr( file.find_last_of( '/' ) == limen::stl::string::npos ? 0 : file.find_last_of( '/' ) + 1 );
		if ( const auto dot = name.find_last_of( '.' ); dot != limen::stl::string::npos ) name = name.substr( 0, dot );
		// a copy of a copy numbers from the original: light_2's copy is light_3
		if ( const auto under = name.find_last_of( '_' ); under != limen::stl::string::npos && under + 1 < name.size() && name.find_first_not_of( "0123456789", under + 1 ) == limen::stl::string::npos ) name = name.substr( 0, under );
		return name.empty() ? limen::stl::string( "entity" ) : name;
	}
	// the first free stem_N.json in a folder, from 2
	limen::stl::string unusedFile( const limen::stl::string& dir, const limen::stl::string& stem ) {
		for ( int n = 2; n < 100000; ++n ) if ( const auto file = FMT_FORMAT( "{}{}_{}.json", dir, stem, n ); !limen::vfs::exists( file ) ) return file;
		return "";
	}
	// the ancestor file whose assets list an entity's file, up to the scene's, and its entry there
	limen::stl::string listingOf( limen::Object& entity, limen::description::Child* as ) {
		const auto file = ::sourceOf( entity );
		if ( file.empty() ) return "";
		for ( limen::Entity* at = entity.hasParent() ? &entity.getParent() : NULL; at; at = at->hasParent() ? &at->getParent() : NULL ) {
			const auto listing = at == (limen::Entity*) &limen::scene::current() ? ::sceneFile() : ::sourceOf( at->as<limen::Object>() ); // the scene's: where the editor saves it
			const auto* description = listing.empty() ? NULL : limen::description::load( listing );
			if ( !description ) continue;
			for ( const auto& child : description->children ) if ( child.file == file ) { if ( as ) *as = child; return listing; }
		}
		return "";
	}
	// the highest entity ID used in a file: its `next id` and entities, plus IDs added since, saved or not; an undone add's ID stays used, as a saved
	// delete's does
	uint32_t highestIdIn( const limen::stl::string& file ) {
		uint32_t highest = 0;
		if ( const auto* d = file.empty() ? NULL : limen::description::load( file ) ) {
			if ( d->nextId ) highest = d->nextId - 1;
			for ( const auto& entity : d->entities ) if ( entity.id.kind == limen::description::Id::SOURCE ) highest = std::max( highest, entity.id.value );
		}
		const auto count = [&]( const limen::stl::string& id, const Recipe& r ) {
			if ( r.scope != file || id.empty() ) return;
			const auto entityId = limen::description::Id::of( limen::description::split( id ).second );
			if ( entityId.kind == limen::description::Id::SOURCE ) highest = std::max( highest, entityId.value );
		};
		for ( const auto& [ id, r ] : ::added ) count( id, r );
		for ( const auto* list : { &::undos, &::redos } ) for ( const auto& c : *list ) if ( c.kind == Change::ADDED || c.kind == Change::REMOVED ) count( c.key.id, c.recipe );
		return highest;
	}
	uint32_t nextIdOf( const limen::stl::string& file ) { return ::highestIdIn( file ) + 1; }
	// makes a file entity under a parent as its file would; `scope` is its ID's file, an added entity's file to be written
	limen::Object& makeInline( limen::Object& parent, std::shared_ptr<const limen::description::Description> description, const limen::stl::vector<const limen::description::Description*>& over, const limen::stl::string& scope ) {
		const auto type = description->typed();
		auto& entity = limen::instantiator::instantiate( type.empty() ? "Object" : type ).as<limen::Object>();
		parent.addChild( entity );
		limen::description::Placement placement;
		placement.root = parent.getComponent<limen::ObjectBehavior::State>().system.root;
		for ( const auto* layer : over ) placement.over.emplace_back( std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), layer ) );
		entity.load( std::move( description ), std::move( placement ) );
		auto& origin = entity.getComponent<limen::description::Origin>();
		origin.fromFile = true;
		origin.scope = scope;
		entity.initialize();
		return entity;
	}
	// remakes an entity from its recipe: its node, description or file; NULL if it can't
	limen::Object* remake( const Key& key, const Recipe& r ) {
		auto& scene = limen::scene::current();
		limen::Object* entity = NULL;
		if ( r.node ) {
			const auto place = ::placeOf( key );
			if ( !place.root ) return NULL;
			auto& root = *place.root;
			::setDelta( key, r.delta ); // its delta as it was, no longer ignored
			if ( !limen::graph::entityOf( root, place.index ) ) limen::graph::spawnUnmade( root, place.index ); // left out as its region came back
			else limen::graph::spawn( root, place.index );
			entity = limen::graph::entityOf( root, place.index );
		} else {
			auto* parent = ::placeOf( r.parent ).entity; // a file entity's: never a bone (only nodes are anchored to one)
			if ( !parent ) parent = &scene;
			if ( r.description ) entity = &::makeInline( *parent, r.description, r.over, r.scope );
			else if ( !r.child.file.empty() ) {
				// as its listing makes it
				entity = &parent->loadChild( r.child.file, false );
				entity->getComponent<limen::description::Origin>().fromFile = !r.target.file.empty();
				entity->initialize();
			}
		}
		if ( entity && r.hasState ) ::restore( *entity, r.state );
		if ( entity ) if ( const auto id = limen::description::idOf( *entity ); !id.empty() ) limen::record::unmark( scene, id ); // back again
		return entity;
	}
	// removes an entity from the scene; a node is despawned and ignored by its delta
	void takeOut( limen::Object* entity, const Key& key, const Recipe& r ) {
		if ( entity && ::selection() == entity ) ::choose( NULL );
		if ( r.node ) {
			if ( const auto place = ::placeOf( key ); place.root ) {
				// ignored by its delta, so not respawned with its region
				auto delta = r.delta ? *r.delta : limen::description::Description{};
				delta.flags |= limen::description::Description::IGNORE_SET | limen::description::Description::IGNORE;
				::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
				limen::graph::despawn( *place.root, place.index );
				return;
			}
		}
		if ( !entity ) return;
		const auto id = limen::description::idOf( *entity );
		entity->queueDeletion();
		if ( !id.empty() ) limen::record::unmark( limen::scene::current(), id ); // the editor's delete is saved to its file, not recorded as the game's
	}
	void remember( Change&& change ) {
		::undos.emplace_back( std::move( change ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// the editor's state of an entity under its new ID, the IDs under it (its inline entities', its nodes') too: history, edits, adds and removes, lookups
	void rekey( const limen::stl::string& from, const limen::stl::string& to ) {
		if ( from.empty() || to.empty() || from == to ) return;
		const auto moved = [&]( const limen::stl::string& id ) {
			if ( id == from ) return to;
			if ( id.size() > from.size() && id.starts_with( from ) && ( id[from.size()] == '#' || id[from.size()] == '/' ) ) return to + id.substr( from.size() );
			return id;
		};
		const auto rekeyed = [&]( Key& key ) { key.id = moved( key.id ); };
		for ( auto* list : { &::undos, &::redos } ) for ( auto& change : *list ) { rekeyed( change.key ); rekeyed( change.recipe.parent ); }
		rekeyed( ::pending.key );
		const auto byKey = [&]( auto& map ) {
			std::remove_reference_t<decltype( map )> out;
			for ( auto& [ key, value ] : map ) { auto now = key; rekeyed( now ); out.emplace( std::move( now ), std::move( value ) ); }
			map = std::move( out );
		};
		byKey( ::edits );
		byKey( ::onReturn );
		const auto byId = [&]( auto& map ) {
			std::remove_reference_t<decltype( map )> out;
			for ( auto& [ id, value ] : map ) out.emplace( moved( id ), std::move( value ) );
			map = std::move( out );
		};
		byId( ::added );
		byId( ::removed );
		byId( ::uidById );
	}
	// adds an entity to the scene file with its next ID, under `under` (default the scene)
	limen::Object* add( limen::description::Description description, limen::Object* under ) {
		auto& scene = limen::scene::current();
		::commit();
		Recipe r;
		r.scope = ::sceneFile();
		description.id = { limen::description::Id::SOURCE, ::nextIdOf( r.scope ) };
		r.target.file = r.scope;
		r.target.at = { description.id.text() };
		r.description = std::make_shared<const limen::description::Description>( std::move( description ) );
		r.parent = ::keyOf( under ? *under : scene.as<limen::Object>() );
		auto* entity = ::remake( {}, r );
		if ( !entity ) return NULL;
		Change change; change.kind = Change::ADDED; change.key = ::keyOf( *entity ); change.recipe = r;
		if ( !change.key.id.empty() ) ::added[change.key.id] = r;
		::remember( std::move( change ) );
		::choose( entity );
		return entity;
	}
	// adds an engine.editor.add item (a file to import, or a definition) at the pivot
	limen::stl::string addTemplate( const limen::stl::string& file ) {
		if ( file.empty() ) return "error: an add names a file";
		limen::description::Builder added;
		added.prefab( limen::io::resolveURI( file, limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.root ) );
		added.position( ::orbit.pivot ).orientation( { 0, 0, 0, 1 } ).scale( { 1, 1, 1 } );
		for ( const auto& message : added.report().messages ) LIMEN_MSG_WARNING( "the add of {}: {}", file, message );
		auto* entity = ::add( added.build() );
		return entity ? FMT_FORMAT( "added {} ({})", entity->name(), entity->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	// adds an entity that loads a model file, from `/model.json`; `mounted`: a game model keyed by its file, a ragdoll when its physics is one
	// (limen::graph::ragdoll), else holdable with a box body
	limen::stl::string addModel( const limen::stl::string& uri, bool mounted ) {
		limen::description::Builder added;
		added.name( limen::io::basename( uri.ends_with( "/graph.json" ) ? limen::io::directory( uri ) : uri ) ).prefab( limen::io::resolveURI( "/model.json" ) ).asset( uri );
		added.set( "graph.baking.enabled", false ); // baked from the World tab's Bake, as the map is
		if ( mounted ) added.set( "graph.key", uri );
		if ( mounted && limen::graph::ragdoll( uri ) ) added.set( "graph.renderer.skinned", true ).set( "graph.physics.ragdoll", true );
		else if ( mounted ) {
			added.set( "holdable", true );
			added.set( "physics.type", (uint8_t) limen::ObjectBehavior::OBB ).set( "physics.mass", 25.0f ).set( "physics.model mass", true );
		}
		added.position( ::orbit.pivot ).orientation( { 0, 0, 0, 1 } ).scale( { 1, 1, 1 } );
		for ( const auto& message : added.report().messages ) LIMEN_MSG_WARNING( "the add of {}: {}", uri, message );
		auto* entity = ::add( added.build() );
		return entity ? FMT_FORMAT( "added {} ({})", entity->name(), entity->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	// a copy beside an entity, under its parent, as a scene file entity: its file entry's description (a whole file: an import of it) plus its edits
	limen::stl::string duplicate( limen::Object& entity ) {
		limen::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, owner, index ) ) return FMT_FORMAT( "{} is not duplicated: it is a node of its graph", entity.name() );
		const auto key = ::keyOf( entity );
		const auto* origin = limen::description::originOf( entity );
		limen::description::Description copy;
		limen::stl::string file;
		limen::stl::vector<limen::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, file, at ) ) {
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not duplicated: it is of its instance's prefab (duplicate the instance)", entity.name() );
			copy = *origin->description;
		} else {
			const auto from = ::sourceOf( entity );
			const auto* fileDescription = from.empty() ? NULL : limen::description::load( from );
			if ( !fileDescription ) return FMT_FORMAT( "{} is not duplicated: it has no file (made by the game)", entity.name() );
			copy.prefabs = { fileDescription };
		}
		// its edits, script properties and its nodes' included
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::putProperties( copy, entity, it->second.sets() ); ::putProperties( copy, entity, it->second.reset, false ); }
		::putNodeEdits( copy, entity );
		// under the same parent: a scene file entity by its ID, else the scene
		copy.parent = {};
		auto* under = entity.hasParent() ? &entity.getParent().as<limen::Object>() : NULL;
		if ( under ) {
			if ( !limen::graph::nodeOf( *under ) && ::entryOf( ::keyOf( *under ).id, file, at ) && at.size() == 1 && file == ::sceneFile() ) copy.parent = limen::description::Id::of( at.front() );
			else if ( (limen::Entity*) under != (limen::Entity*) &limen::scene::current() ) under = NULL; // not a scene file entity: the scene
		}
		// offset across the view by its width; placed under its parent's transform as the original is, or at its world place under another
		pod::Transform<> transform = entity.hasComponent<pod::Transform<>>() ? entity.getComponent<pod::Transform<>>() : pod::Transform<>{};
		const bool referenced = transform.reference && under;
		if ( !referenced ) transform = limen::transform::flatten( transform );
		float width = 1.0f;
		if ( entity.hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity.getComponent<pod::PhysicsBody>() ); width = std::max( 0.25f, limen::vector::norm( bounds.max - bounds.min ) * 0.75f ); }
		transform.position += limen::transform::axes( limen::editor::transformOf( ::orbit ) ).right * width;
		copy.transform.position = transform.position;
		copy.transform.orientation = transform.orientation;
		copy.transform.scale = transform.scale;
		copy.transformSet = limen::description::Description::POSITION | limen::description::Description::ORIENTATION | limen::description::Description::SCALE | ( referenced ? limen::description::Description::REFERENCE : 0 );
		copy.anchor = "";
		auto* added = ::add( std::move( copy ), under );
		return added ? FMT_FORMAT( "duplicated {} ({})", added->name(), added->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	// a description's entry at a target: a file entity or a node delta; NULL if missing, unless `make` creates it (never one of the file's own
	// entities, which only an add makes)
	limen::description::Description* entryIn( limen::description::Description& file, const Target& t, bool make ) {
		using Description = limen::description::Description;
		auto* at = &file;
		const auto step = [&]( limen::stl::vector<Description>& list, const limen::stl::string& id ) -> Description* {
			const auto key = limen::description::Id::of( id );
			if ( const auto it = std::find_if( list.begin(), list.end(), [&]( const Description& d ) { return d.id == key; } ); it != list.end() ) return &*it;
			if ( !make || !key.valid() || &list == &file.entities ) return NULL;
			Description entry;
			entry.id = key;
			return &*list.insert( std::upper_bound( list.begin(), list.end(), entry, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( entry ) );
		};
		for ( const auto& id : t.at ) if ( !( at = step( at->entities, id ) ) ) return NULL;
		for ( const auto& id : t.nodes ) if ( !( at = step( at->deltas, id ) ) ) return NULL;
		return at;
	}
	// a target's entry in its file as saved
	const limen::description::Description* entryAt( const Target& t ) {
		const auto* at = t.file.empty() ? NULL : limen::description::load( t.file );
		for ( const auto& id : t.at ) {
			if ( !at ) return NULL;
			const auto key = limen::description::Id::of( id );
			const auto it = std::find_if( at->entities.begin(), at->entities.end(), [&]( const limen::description::Description& e ) { return e.id == key; } );
			at = it == at->entities.end() ? NULL : &*it;
		}
		for ( const auto& id : t.nodes ) if ( at ) at = at->delta( limen::description::Id::of( id ) );
		return at;
	}
	// whether a description gives a property: a struct table's value, or a script's key
	bool says( const limen::description::Description& d, const limen::stl::string& name ) {
		if ( const auto* path = limen::description::path( name ) ) { limen::description::Value value; return limen::description::find( d.values, path->hash, value ); }
		if ( d.pending.empty() ) return false;
		ext::json::Value keys;
		limen::stl::reader r( d.pending.data(), d.pending.size() );
		limen::property::bytes::get( r, keys );
		return ::memberAt( keys, limen::string::split( name, "." ) ) != NULL;
	}
	// whether a save would write nothing of an edit: a node's delta as loaded; an entity as loaded, with no reset of a key its file has
	bool savesNothing( const Key& key, limen::Object* entity, const Edits& edit ) {
		if ( ::placeOf( key ).isNode() ) return ::same( ::deltaOf( key ), edit.delta );
		if ( !entity || !::isAsLoaded( *entity, edit ) ) return false;
		if ( edit.reset.empty() ) return true;
		const auto* entry = ::entryAt( ::targetOf( key, entity ) );
		return !entry || std::none_of( edit.reset.begin(), edit.reset.end(), [&]( const limen::stl::string& name ) { return ::says( *entry, name ); } );
	}
	// whether the saved files have it: a node or prefab entity unless ignored, a file entity by its entry, a child file by its listing's assets
	bool inFiles( const Recipe& r ) {
		using Description = limen::description::Description;
		const auto& t = r.target;
		if ( !r.node ) {
			const auto* file = t.file.empty() ? NULL : limen::description::load( t.file );
			if ( !file ) return false;
			if ( !r.description ) return std::any_of( file->children.begin(), file->children.end(), [&]( const limen::description::Child& c ) { return c.file == r.child.file; } );
		}
		const auto* entry = ::entryAt( t );
		if ( !entry && !r.node && t.at.size() < 2 ) return false; // its own entry is gone; a prefab entity exists through its prefab
		return !( entry && ( entry->flags & Description::IGNORE_SET ) && ( entry->flags & Description::IGNORE ) );
	}
	// deletes an entity, undoably
	// how an entity is made again: an unsaved add's recipe, a node's delta, a file entity's description and entry, or a child file as its listing lists it
	Recipe recipeOf( limen::Object& entity, const Key& key ) {
		Recipe r;
		if ( const auto it = key.id.empty() ? ::added.end() : ::added.find( key.id ); it != ::added.end() && !it->second.scope.empty() ) r = it->second; // an unsaved add: remade as added
		else {
			limen::Object* owner = NULL; int32_t index = -1;
			const auto* origin = limen::description::originOf( entity );
			limen::stl::string file;
			limen::stl::vector<limen::stl::string> at;
			if ( ::nodeOf( entity, owner, index ) ) {
				r.node = true;
				r.delta = ::deltaOf( key );
				r.target = ::targetOf( key, &entity );
			} else if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, file, at ) ) {
				// a file entity: its description (a saved add owns it) and its entry
				r.description = std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), origin->description );
				for ( const auto& own : origin->own ) if ( own.get() == origin->description ) r.description = own;
				r.over = origin->over;
				r.scope = origin->scope;
				r.target.file = file;
				r.target.at = at;
			} else {
				// a child file, as its listing lists it
				r.child.file = ::sourceOf( entity );
				r.target.file = ::listingOf( entity, &r.child );
			}
		}
		r.parent = entity.hasParent() ? ::keyOf( entity.getParent().as<limen::Object>() ) : Key{};
		r.state = ::stateOf( entity ); r.hasState = true;
		return r;
	}
	// what a save writes of a taken out entity and its descendants: no adds of them, a removal of those its files say
	void takenOut( const limen::stl::string& id, const Recipe& r ) {
		::added.erase( id );
		::removed.erase( id );
		if ( ::inFiles( r ) ) ::removed[id] = r;
		for ( const auto& [ at, recipe ] : r.descendants ) ::takenOut( at, recipe );
	}
	// deletes an entity, undoably, with its descendants a file or an add made (taken out with it, made again with it)
	limen::stl::string discard( limen::Object& entity ) {
		auto& scene = limen::scene::current();
		if ( &entity == &scene || &entity == ::cameraEntity || &entity == &scene.getPlayer() ) return FMT_FORMAT( "{} is not taken out", entity.name() );
		::commit();
		const auto key = ::keyOf( entity );
		const auto name = entity.name();
		auto r = ::recipeOf( entity, key );
		if ( !r.node ) {
			const std::function<void( limen::Object&, Recipe& )> gather = [&]( limen::Object& at, Recipe& into ) {
				for ( auto* child : at.getChildren() ) {
					auto& descendant = child->as<limen::Object>();
					const auto descendantKey = ::keyOf( descendant );
					if ( descendantKey.id.empty() || limen::graph::nodeOf( descendant ) ) continue; // made by the game, or its model's
					auto recipe = ::recipeOf( descendant, descendantKey );
					if ( !recipe.description && recipe.child.file.empty() ) continue;
					auto& entry = into.descendants.emplace_back();
					entry.id = descendantKey.id;
					entry.recipe = std::move( recipe );
					gather( descendant, entry.recipe );
				}
			};
			gather( entity, r );
		}
		const bool again = r.node || r.description || !r.child.file.empty(); // none of these: made by the game, can't be remade
		::takeOut( &entity, key, r );
		if ( !key.id.empty() ) ::takenOut( key.id, r );
		if ( !again ) return FMT_FORMAT( "took out {} (it can't be undone: made by the game)", name );
		Change change; change.kind = Change::REMOVED; change.key = key; change.recipe = r;
		::remember( std::move( change ) );
		return FMT_FORMAT( "took out {}", name );
	}
	// undoes or redoes an add or a delete; the next save writes it against what the files say then
	void restructure( Change& change, bool back ) {
		const bool making = ( change.kind == Change::ADDED ) != back; // an add redone or a delete undone
		const auto& addedMap = change.mapBytes; // the file an add wrote: written again with it, taken off by the save after its undo
		const auto id = change.key.id;
		if ( making ) {
			if ( !addedMap.file.empty() && !limen::vfs::exists( addedMap.file ) ) limen::vfs::write( addedMap.file, addedMap.after.data(), addedMap.after.size() );
			auto* entity = ::remake( change.key, change.recipe );
			if ( !entity ) return;
			// to write: the add again, or no delete; an ID-less entity has a new uid
			const std::function<void( const limen::stl::string&, const Recipe& )> madeAgain = [&]( const limen::stl::string& at, const Recipe& r ) {
				::removed.erase( at );
				if ( !::inFiles( r ) ) ::added[at] = r;
			};
			if ( id.empty() ) change.key = ::keyOf( *entity );
			else madeAgain( id, change.recipe );
			// its descendants, under it (parents first)
			const std::function<void( const Recipe& )> descendants = [&]( const Recipe& r ) {
				for ( const auto& [ at, recipe ] : r.descendants ) {
					if ( !::remake( { at }, recipe ) ) continue;
					madeAgain( at, recipe );
					descendants( recipe );
				}
			};
			descendants( change.recipe );
			::choose( entity );
		} else {
			// a node not made now (a bone no one holds) is ignored by its delta, not made to be taken out
			auto* entity = ::placeOf( change.key ).entity;
			if ( !entity && !change.recipe.node ) return;
			if ( entity ) { change.recipe.state = ::stateOf( *entity ); change.recipe.hasState = true; }
			if ( !id.empty() ) ::takenOut( id, change.recipe );
			::takeOut( entity, change.key, change.recipe ); // its descendants with it; a map file it wrote is taken off by the next save (`unmapped`)
		}
	}
}
#endif
