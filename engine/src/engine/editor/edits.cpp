#include "common.h"

#if LIMEN_USE_IMGUI
// what an edit is kept as: an entity's key, its place in the files, the deltas over what was loaded, the edits waiting for a save
namespace limen::editor::internal {
	limen::stl::unordered_map<limen::stl::string, size_t> uidById;
	Key keyOf( limen::Object& entity ) {
		auto id = limen::description::spawned( entity ) ? limen::stl::string() : limen::description::idOf( entity );
		if ( id.empty() ) {
			limen::Object* root = NULL; int32_t index = -1;
			if ( ::nodeOf( entity, root, index ) ) return { "", root->uid(), index };
			return { "", entity.uid() };
		}
		::uidById[id] = entity.uid();
		return { std::move( id ) };
	}
	bool under( limen::Entity& root, const limen::Entity* entity ) {
		for ( auto* child : root.getChildren() ) if ( child == entity || ::under( *child, entity ) ) return true;
		return false;
	}
	// the prefix of a root's node IDs, its own ID's (limen::description::join); "" if none
	limen::stl::string nodesUnder( limen::Object& root ) {
		const auto id = limen::description::idOf( root );
		if ( id.empty() ) return "";
		return id + ( id.find( '#' ) == limen::stl::string::npos ? "#" : "/" );
	}
	Place placeOf( const Key& key ) {
		Place place;
		auto& scene = limen::scene::current();
		limen::Object* entity = NULL;
		if ( key.id.empty() && key.node >= 0 ) {
			// a node without an ID: by root and index, edited live like other ID-less entities
			auto* root = ::inScene( key.uid );
			if ( !root || !limen::graph::instanceOf( *root ) || key.node >= (int32_t) limen::graph::modelOf( *root ).nodes.size() ) return place;
			place.root = root;
			place.index = key.node;
			if ( auto* e = limen::graph::entityOf( *root, key.node ); e && ::under( *root, e ) ) place.entity = e;
			return place;
		}
		if ( key.id.empty() ) entity = ::inScene( key.uid );
		else if ( const auto it = ::uidById.find( key.id ); it != ::uidById.end() ) if ( auto* e = ::inScene( it->second ); e && limen::description::idOf( *e ) == key.id ) entity = e;
		if ( !entity && !key.id.empty() ) {
			// a node, present or away, under a topmost root; else a file's entity, caching every ID seen on the way
			scene.process( [&]( limen::Entity* e ) {
				auto& object = e->as<limen::Object>();
				if ( place.top || !limen::graph::instanceOf( object ) || limen::graph::nodeOf( object ) ) return;
				const auto under = ::nodesUnder( object );
				if ( under.empty() || !key.id.starts_with( under ) ) return;
				auto nodes = limen::string::split( key.id.substr( under.size() ), "/" );
				if ( nodes.empty() || limen::graph::nodeOf( limen::graph::modelOf( object ), nodes.front() ) < 0 ) return;
				place.top = &object;
				place.nodes = std::move( nodes );
			});
			limen::stl::unordered_set<limen::stl::string> seen; // an ID used twice, a file listed twice: the first wins
			if ( !place.top ) scene.process( [&]( limen::Entity* e ) {
				auto id = limen::description::idOf( *e );
				if ( id.empty() || !seen.insert( id ).second ) return;
				if ( id == key.id ) entity = &e->as<limen::Object>();
				::uidById[std::move( id )] = e->uid();
			});
		}
		if ( entity ) {
			// a node: up through its roots to the topmost
			limen::Object* root = NULL; int32_t index = -1;
			for ( limen::Object* at = entity; ::nodeOf( *at, root, index ); at = root ) {
				if ( !place.top ) { place.root = root; place.index = index; }
				place.nodes.insert( place.nodes.begin(), limen::graph::idOf( limen::graph::modelOf( *root ), index ) );
				place.top = root;
			}
			// a node the game deleted is still mapped to its node; only one under its root counts
			place.entity = !place.root || ::under( *place.root, entity ) ? entity : NULL;
			if ( place.entity && !key.id.empty() ) ::uidById[key.id] = entity->uid();
			return place;
		}
		// down the node IDs while each instance exists: the last one's root, index and entity
		limen::Object* at = place.top;
		for ( size_t n = 0; at && limen::graph::instanceOf( *at ) && n < place.nodes.size(); ++n ) {
			const auto index = limen::graph::nodeOf( limen::graph::modelOf( *at ), place.nodes[n] );
			if ( index < 0 ) break;
			if ( n + 1 == place.nodes.size() ) { place.root = at; place.index = index; break; }
			at = limen::graph::entityOf( *at, index );
		}
		if ( auto* e = place.root ? limen::graph::entityOf( *place.root, place.index ) : NULL; e && ::under( *place.root, e ) ) {
			place.entity = e;
			::uidById[key.id] = e->uid();
		}
		return place;
	}
	// the key's entity now, NULL while its region is away; a bone without one is made for the edit, a handle
	limen::Object* entityOf( const Key& key ) {
		const auto place = ::placeOf( key );
		if ( !place.entity && place.root && place.index >= 0 && !limen::graph::entityOf( *place.root, place.index ) ) return limen::animator::attach( *place.root, place.index, limen::animator::EDITOR );
		return place.entity;
	}
	// a root's layer of the editor's node deltas (EDITS), in its Origin and carried by a reload of its graph; null if it has none
	std::shared_ptr<const limen::description::Description> editLayerOf( const limen::Object& root ) {
		if ( const auto* origin = limen::description::originOf( root ) ) for ( const auto& layer : origin->own ) if ( layer && ( layer->flags & limen::description::Description::EDITS ) ) return layer;
		return NULL;
	}
	// a node's delta in a layer, held by the layer; null if it has none
	std::shared_ptr<const limen::description::Description> nodeDeltaOf( const std::shared_ptr<const limen::description::Description>& layer, const limen::description::Id& id ) {
		const auto* delta = layer ? layer->delta( id ) : nullptr;
		return delta ? std::shared_ptr<const limen::description::Description>( layer, delta ) : NULL;
	}
	// a node's deltas along its root's layers, the editor's layer left out: as loaded
	limen::stl::vector<std::shared_ptr<const limen::description::Description>> loadedDeltasOf( const limen::Object& root, int32_t index ) {
		limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
		const auto& node = limen::graph::modelOf( root ).nodes[index].description;
		const auto* origin = limen::description::originOf( root );
		if ( !node || !node->id.valid() || !origin ) return out;
		for ( const auto& layer : origin->shared() ) if ( layer && !( layer->flags & limen::description::Description::EDITS ) ) if ( const auto* delta = layer->delta( node->id ) ) {
			if ( delta->flags & limen::description::Description::WHOLE ) out.clear(); // an outer node's editor delta
			out.emplace_back( layer, delta );
		}
		return out;
	}
	// a node's deltas merged into one; an offset there is made absolute, since the editor's delta stands for them and is saved as their difference
	std::shared_ptr<const limen::description::Description> mergedOf( const limen::Object& root, int32_t index, const limen::stl::vector<std::shared_ptr<const limen::description::Description>>& layers ) {
		using Description = limen::description::Description;
		const auto& model = limen::graph::modelOf( root );
		if ( layers.empty() ) return NULL;
		if ( layers.size() == 1 && !( layers.front()->transformSet & Description::OFFSET ) ) return layers.front();
		auto merged = std::make_shared<Description>( *layers.front() );
		for ( size_t i = 1; i < layers.size(); ++i ) limen::description::overlay( *merged, *layers[i] );
		if ( merged->transformSet & Description::OFFSET ) {
			limen::stl::vector<const Description*> all;
			if ( const auto& node = model.nodes[index].description ) { all = node->chain(); std::reverse( all.begin(), all.end() ); }
			for ( const auto& layer : layers ) all.emplace_back( layer.get() );
			const auto at = limen::description::placed( all );
			merged->transform.position = at.position;
			merged->transform.orientation = at.orientation;
			merged->transformSet = (uint8_t) ( ( merged->transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION );
		}
		return merged;
	}
	// a node's delta: the editor's (WHOLE: the layers' merged, then edited), else its root's layers merged
	std::shared_ptr<const limen::description::Description> deltaIn( const limen::Object& root, int32_t index ) {
		const auto& model = limen::graph::modelOf( root );
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return NULL;
		if ( const auto& node = model.nodes[index].description ) if ( auto own = ::nodeDeltaOf( ::editLayerOf( root ), node->id ) ) return own;
		return ::mergedOf( root, index, ::loadedDeltasOf( root, index ) );
	}
	// a node's delta over its importer's: what it is respawned with and saved from; a nested instance's node delta lives in the outer node's `deltas`
	std::shared_ptr<const limen::description::Description> deltaOf( const Place& place ) {
		if ( place.root ) return ::deltaIn( *place.root, place.index );
		// a nested node whose outer node is away: read from the top root's delta of that node
		if ( !place.top || place.nodes.size() < 2 ) return NULL;
		const auto outer = ::deltaIn( *place.top, limen::graph::nodeOf( limen::graph::modelOf( *place.top ), place.nodes.front() ) );
		const limen::description::Description* at = outer.get();
		for ( size_t n = 1; at && n < place.nodes.size(); ++n ) at = at->delta( limen::description::Id::of( place.nodes[n] ) );
		return at ? std::shared_ptr<const limen::description::Description>( outer, at ) : NULL; // kept alive by the outer delta
	}
	std::shared_ptr<const limen::description::Description> deltaOf( const Key& key ) { return ::deltaOf( ::placeOf( key ) ); }
	// a delta's bytes without the editor's WHOLE marks, its nested deltas' included: the editor's copy of a delta is that delta
	void unmark( limen::description::Description& d ) { d.flags &= (uint8_t) ~limen::description::Description::WHOLE; for ( auto& nested : d.deltas ) ::unmark( nested ); }
	limen::stl::vector<uint8_t> deltaBytesOf( const limen::description::Description& d ) { auto copy = d; ::unmark( copy ); return limen::description::toStream( copy ); }
	// whether two deltas are equal by their bytes
	bool same( const std::shared_ptr<const limen::description::Description>& a, const std::shared_ptr<const limen::description::Description>& b ) {
		if ( a == b ) return true;
		if ( !a || !b ) return false;
		return ::deltaBytesOf( *a ) == ::deltaBytesOf( *b );
	}
	// a copy of a node's delta, empty if it has none
	limen::description::Description deltaCopy( const Key& key ) { const auto delta = ::deltaOf( key ); return delta ? *delta : limen::description::Description{}; }
	// replaces an entity's layer flagged `flag` (its editor layer, or the editor's delta of it) with `next`: appended if it has none, removed by a null one
	void relayer( limen::Object& entity, uint8_t flag, const std::shared_ptr<const limen::description::Description>& next ) {
		auto* origin = limen::description::originOf( entity );
		if ( !origin ) return;
		const auto over = std::find_if( origin->over.begin(), origin->over.end(), [&]( const limen::description::Description* d ) { return d && ( d->flags & flag ); } );
		const auto* previous = over != origin->over.end() ? *over : nullptr;
		if ( previous == next.get() ) return;
		if ( previous ) { if ( next ) *over = next.get(); else origin->over.erase( over ); }
		else if ( next ) origin->over.emplace_back( next.get() );
		const auto own = std::find_if( origin->own.begin(), origin->own.end(), [&]( const std::shared_ptr<const limen::description::Description>& d ) { return previous && d.get() == previous; } );
		if ( own != origin->own.end() ) { if ( next ) *own = next; else origin->own.erase( own ); }
		else if ( next ) origin->own.emplace_back( next );
	}
	// sets a node's delta in its root's editor layer, a null one removes it: the layer is copied and swapped in; the node's delta as the layer holds it
	std::shared_ptr<const limen::description::Description> putEdit( limen::Object& root, const limen::description::Id& id, const limen::description::Description* delta ) {
		using Description = limen::description::Description;
		const auto previous = ::editLayerOf( root );
		Description layer = previous ? *previous : Description{};
		layer.flags |= Description::EDITS;
		auto& deltas = layer.deltas;
		const auto it = std::lower_bound( deltas.begin(), deltas.end(), id, []( const Description& d, const limen::description::Id& i ) { return d.id < i; } );
		const bool there = it != deltas.end() && it->id == id;
		if ( delta ) { if ( there ) *it = *delta; else deltas.insert( it, *delta ); }
		else if ( there ) deltas.erase( it );
		else return NULL; // none to remove
		const auto next = deltas.empty() ? NULL : std::make_shared<const Description>( std::move( layer ) );
		::relayer( root, Description::EDITS, next );
		return ::nodeDeltaOf( next, id );
	}
	// sets a node's editor delta, NULL to remove it
	void setDelta( const Key& key, std::shared_ptr<const limen::description::Description> delta ) {
		using Description = limen::description::Description;
		if ( key.id.empty() ) return; // no ID to keep it by
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) return;
		const auto& nodes = place.nodes;
		const auto id = limen::description::Id::of( nodes.back() );
		if ( delta && ( delta->id != id || !( delta->flags & Description::WHOLE ) ) ) { auto own = *delta; own.id = id; own.flags |= Description::WHOLE; delta = std::make_shared<const Description>( std::move( own ) ); }
		// back to as loaded: the editor's layer lets go of it
		if ( delta && place.root ) {
			auto loaded = ::mergedOf( *place.root, place.index, ::loadedDeltasOf( *place.root, place.index ) );
			if ( !loaded ) { auto none = std::make_shared<Description>(); none->id = id; loaded = none; }
			if ( ::same( delta, loaded ) ) delta = NULL;
		}
		if ( place.root ) {
			const auto held = ::putEdit( *place.root, id, delta.get() );
			// the entity, in the scene or detached, layered as it would be respawned: region records are taken against its layers
			if ( auto* entity = limen::graph::entityOf( *place.root, place.index ) ) ::relayer( *entity, Description::WHOLE, held );
		}
		// a nested node's delta also goes into the top root's delta of the outer node, which it is respawned from
		if ( nodes.size() < 2 ) return;
		const auto outer = ::deltaIn( *place.top, limen::graph::nodeOf( limen::graph::modelOf( *place.top ), nodes.front() ) );
		if ( !outer && !delta ) return;
		auto outerDelta = outer ? *outer : limen::description::Description{};
		outerDelta.id = limen::description::Id::of( nodes.front() );
		outerDelta.flags |= Description::WHOLE;
		// down the nested deltas, making missing ones
		const auto byId = []( const limen::description::Description& a, const limen::description::Description& b ) { return a.id < b.id; };
		auto* at = &outerDelta;
		for ( size_t n = 1; n < nodes.size(); ++n ) {
			const auto on = limen::description::Id::of( nodes[n] );
			auto it = std::find_if( at->deltas.begin(), at->deltas.end(), [&]( const limen::description::Description& d ) { return d.id == on; } );
			const bool last = n + 1 == nodes.size();
			if ( it == at->deltas.end() ) {
				if ( !delta ) return; // nothing there to remove
				limen::description::Description entry;
				entry.id = on;
				it = at->deltas.insert( std::upper_bound( at->deltas.begin(), at->deltas.end(), entry, byId ), std::move( entry ) );
			}
			if ( !last ) { at = &*it; continue; }
			if ( delta ) *it = *delta;
			else at->deltas.erase( it );
		}
		auto next = ::putEdit( *place.top, outerDelta.id, &outerDelta );
		// the outer node's entity and the nested ones down to this node's, layered from it as they would be made now (a remade outer node has it as a layer);
		// this node's own entity, while its root exists, from that root's editor layer above
		limen::Object* root = place.top;
		for ( size_t n = 0; root && n < nodes.size(); ++n ) {
			if ( n + 1 == nodes.size() && place.root ) break;
			auto* entity = limen::graph::entityOf( *root, limen::graph::nodeOf( limen::graph::modelOf( *root ), nodes[n] ) );
			if ( !entity ) break;
			::relayer( *entity, Description::WHOLE, next );
			if ( n + 1 == nodes.size() || !limen::graph::instanceOf( *entity ) ) break;
			next = ::nodeDeltaOf( next, limen::description::Id::of( nodes[n + 1] ) );
			root = entity;
		}
	}
	// the file an entity is made from, its description's source; "" for one with none (an inline entity, a node, one made in code)
	limen::stl::string sourceOf( const limen::Object& entity ) {
		const auto* origin = limen::description::originOf( entity );
		return origin && origin->description ? origin->description->source : limen::stl::string();
	}
	// a file entity's ID (file#7, or file#7/1 inside an instance's prefab) split into the file and the entity IDs down to it
	bool entryOf( const limen::stl::string& id, limen::stl::string& file, limen::stl::vector<limen::stl::string>& at ) {
		const auto hash = id.find( '#' );
		if ( hash == limen::stl::string::npos ) return false;
		file = id.substr( 0, hash );
		at = limen::string::split( id.substr( hash + 1 ), "/" );
		return !file.empty() && !at.empty();
	}
	limen::stl::unordered_map<Key, Edits> edits;
	Edits& editsOf( const Key& key, limen::Object* entity ) {
		auto it = ::edits.find( key );
		if ( it != ::edits.end() ) return it->second;
		auto& edit = ::edits[key];
		if ( entity && entity->hasComponent<pod::Transform<>>() ) edit.transform = entity->getComponent<pod::Transform<>>();
		edit.delta = ::deltaOf( key );
		return edit;
	}
	Edits& editsOf( limen::Object& entity ) { return ::editsOf( ::keyOf( entity ), &entity ); }
	limen::stl::unordered_set<size_t> rebuilds;
	size_t rebuilt = 0;
	void queueRebuild( limen::Object& entity, const limen::stl::string& name ) {
		const auto bound = limen::property::find( entity, name );
		if ( bound.binding && limen::graph::isImporterTable( bound.binding->table ) && limen::graph::instanceOf( entity ) ) ::rebuilds.insert( entity.uid() );
	}
	// a property's value before its first change
	void keepLoaded( Edits& edit, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before ) {
		for ( const auto& p : edit.loaded ) if ( p.first == name ) return;
		edit.loaded.emplace_back( name, before );
	}
	void recordMove( limen::Object& entity, const pod::Transform<>& before ) {
		const auto& current = entity.getComponent<pod::Transform<>>();
		if ( current.position == before.position && current.orientation == before.orientation && current.scale == before.scale ) return;
		const auto key = ::keyOf( entity );
		const bool first = !::edits.count( key );
		auto& edit = ::editsOf( key, &entity );
		if ( first ) edit.transform = before;
		edit.moved = true;
		::describeTransform( entity, key, edit );
	}
	void revert( limen::Object& entity ) {
		const auto key = ::keyOf( entity );
		auto it = ::edits.find( key );
		if ( it == ::edits.end() ) return;
		::setDelta( key, it->second.delta ); // a node's delta as loaded
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			auto* reference = transform.reference;
			transform = it->second.transform;
			transform.reference = reference;
		}
		for ( const auto& [ name, loaded ] : it->second.loaded ) { limen::property::unpack( entity, name, loaded ); ::queueRebuild( entity, name ); }
		limen::animator::letGo( entity ); // a posed bone returns to its animation
		::edits.erase( it );
	}
}
#endif
