#include "common.h"

#if LIMEN_USE_IMGUI
// reading and setting an entity's properties by path, and what each layer under it says
namespace limen::editor::internal {
	// writes a node's changed property or transform into its delta
	void describe( limen::Object& entity, const Key& key, const limen::stl::string& name );

	// a slash path as files nest it (transform/position, metadata/light/power), as `editor get` and `editor set` take it
	limen::stl::vector<limen::stl::string> pathOf( const limen::stl::string& text ) {
		limen::stl::vector<limen::stl::string> path;
		for ( auto& part : limen::string::split( text, "/" ) ) if ( !part.empty() ) path.emplace_back( part );
		return path;
	}
	ext::json::Value* memberAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) && at->contains( key ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the same, creating missing object members (never array elements)
	ext::json::Value* makeAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) || ext::json::isNull( *at ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the property a metadata path is or is inside (a list element, an object member): its name and how many path keys it spans, 0 if none
	std::pair<limen::stl::string, size_t> declaredOf( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where ) {
		for ( size_t n = where.size(); n > 0; --n ) if ( auto name = ::dotted( { where.begin(), where.begin() + n } ); limen::property::find( entity, name ).binding ) return { name, n };
		return { "", 0 };
	}
	// sets a value at a path that is a property or inside one: the whole property is set, recorded for the change in progress and revert, and saved; "" or why not
	limen::stl::string setDeclared( limen::Object& entity, const limen::stl::string& name, size_t depth, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value ) {
		ext::json::Value whole = value;
		if ( depth < where.size() ) {
			whole = limen::property::get( entity, name );
			auto* at = ::memberAt( whole, { where.begin() + depth, where.end() } );
			if ( !at ) at = ::makeAt( whole, { where.begin() + depth, where.end() } ); // a map property's new key, as a file would say it
			if ( !at ) return FMT_FORMAT( "{} has no {}", name, ::dotted( { where.begin() + depth, where.end() } ) );
			if ( at->is<int64_t>( true ) && value.is<double>( true ) ) *at = (int64_t) std::llround( value.as<double>( 0.0 ) ); else *at = value; // an integer stays an integer
		}
		limen::stl::vector<uint8_t> before;
		limen::property::pack( entity, name, before );
		const auto why = limen::property::set( entity, name, whole );
		if ( !why.empty() ) return why;
		::touchProperty( entity, name, before );
		::describe( entity, ::keyOf( entity ), name );
		return "";
	}
	// the layers under an entity's own, farthest first: a node's importer description and prefabs, then what its instance puts between them and its deltas
	// (an imported light's layer); else what its file imports
	limen::stl::vector<const limen::description::Description*> layersUnder( limen::Object& entity ) {
		limen::stl::vector<const limen::description::Description*> layers;
		const auto* origin = limen::description::originOf( entity );
		if ( !origin || !origin->description ) return layers;
		limen::Object* root = NULL; int32_t index = -1;
		const bool node = ::nodeOf( entity, root, index );
		auto chain = origin->description->chain(); // nearest first
		if ( !node && !chain.empty() ) chain.erase( chain.begin() ); // its own entry is what an edit writes; its imports are under it
		layers.assign( chain.rbegin(), chain.rend() );
		if ( !node ) return layers;
		const auto deltas = limen::graph::deltasOf( *root, index );
		const auto isDelta = [&]( const limen::description::Description* layer ) { return ( layer->flags & limen::description::Description::WHOLE ) || std::any_of( deltas.begin(), deltas.end(), [&]( const auto& delta ) { return delta.get() == layer; } ); };
		for ( const auto* over : origin->over ) if ( over && !isDelta( over ) ) layers.emplace_back( over );
		return layers;
	}
	// a property's inherited value (its table default where nothing sets it), as codec bytes and JSON: what a reset sets; false for a script's.
	// `under`: its table already read, as an inspector reads each table once
	bool inheritedOf( limen::Object& entity, const limen::stl::string& name, limen::stl::vector<uint8_t>& out, ext::json::Value* json, const InheritedTable* under ) {
		const auto bound = limen::property::find( entity, name );
		if ( !bound.binding || !bound.property || !bound.binding->table->construct ) return false;
		std::optional<InheritedTable> own;
		if ( !under || &under->table != bound.binding->table ) under = &own.emplace( entity, *bound.binding->table );
		out.clear();
		limen::stl::writer w( out );
		bound.property->codec->pack( bound.property->in( under->at ), w );
		if ( json ) *json = limen::property::write( *bound.property, under->at );
		return true;
	}
	// resets a property to its inherited value in the change in progress; its key is removed from its delta or file on save, not set
	void resetTo( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const limen::stl::string& name ) {
		const auto key = ::keyOf( entity );
		const bool node = limen::graph::nodeOf( entity ) != NULL;
		limen::stl::vector<uint8_t> under, before;
		if ( ::inheritedOf( entity, name, under ) ) {
			::begin( entity );
			limen::property::pack( entity, name, before );
			if ( !limen::property::unpack( entity, name, under ).empty() ) return;
			::touchProperty( entity, name, before );
			::describe( entity, key, name );
		} else if ( const auto bound = limen::property::find( entity, name ); bound.binding ) ::setPath( entity, path, limen::property::fallback( *bound.binding->table, *bound.property ) ); // a script's: its default
		auto& edit = ::editsOf( key, &entity );
		if ( node ) {
			// its delta without the key, saved as it is
			auto delta = ::deltaCopy( key );
			if ( const auto* p = limen::description::path( name ) ) limen::description::erase( delta.values, p->hash );
			::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
		} else if ( !edit.resets( name ) ) edit.reset.emplace_back( name );
		// one that leaves its file nothing to take out is not unsaved
		if ( ::savesNothing( key, &entity, edit ) ) ::edits.erase( key );
	}
	ext::json::Value get( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			if ( path[1] == "position" ) return limen::vector::encode( transform.position );
			if ( path[1] == "scale" ) return limen::vector::encode( transform.scale );
			if ( path[1] == "orientation" ) return limen::vector::encode( transform.orientation );
			if ( path[1] == "rotation" ) return limen::vector::encode( limen::editor::eulerOf( transform.orientation ) * ( 180.0f / PI ) );
		}
		// a property, or a member of one, as the entity holds it
		if ( path.size() > 1 && path[0] == "metadata" ) {
			const limen::stl::vector<limen::stl::string> where( path.begin() + 1, path.end() );
			if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) {
				auto value = limen::property::get( entity, name );
				if ( depth == where.size() ) return value;
				const auto* at = ::memberAt( value, { where.begin() + depth, where.end() } );
				return at ? *at : ext::json::null();
			}
			// a group of properties (metadata/light, metadata/mover/sounds): each member, nested as a file writes them
			ext::json::Value group;
			for ( const auto& b : limen::property::of( entity ) ) for ( const auto& property : b.binding->table->properties ) {
				if ( property.path.size() <= where.size() || !std::equal( where.begin(), where.end(), property.path.begin() ) ) continue;
				if ( auto* at = ::makeAt( group, { property.path.begin() + where.size(), property.path.end() } ) ) *at = limen::property::write( property, b.object );
			}
			if ( !ext::json::isNull( group ) ) return group;
		}
		return ext::json::null(); // undeclared keys don't exist
	}
	bool set( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value ) {
		::begin( entity );
		const bool done = ::assign( entity, path, value );
		if ( done && path[0] == "transform" ) ::markMoving();
		::commit();
		return done;
	}
	// a transform part by its path's name (rotation in degrees); false for none
	bool setPart( pod::Transform<>& transform, const limen::stl::string& part, const ext::json::Value& value ) {
		if ( part == "position" ) transform.position = limen::vector::decode( value, transform.position );
		else if ( part == "scale" ) transform.scale = limen::vector::decode( value, transform.scale );
		else if ( part == "orientation" ) transform.orientation = limen::vector::decode( value, transform.orientation );
		else if ( part == "rotation" ) transform.orientation = limen::editor::orientationOf( limen::vector::decode( value, pod::Vector3f{} ) * ( PI / 180.0f ) );
		else return false;
		return true;
	}
	// within the change in progress
	bool assign( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			// a mapped object's place is its map's: written into it as a handle drag's is, a change of the map's
			if ( ::mappedId( entity ) ) {
				::open = false;
				::mapper.before = ::bytesOf( ::mapper.geom );
				if ( !::setPart( transform, path[1], value ) ) return false;
				::commitMapMove( entity );
				return true;
			}
			const auto key = ::keyOf( entity );
			const bool first = !::edits.count( key );
			const auto before = transform;
			if ( !::setPart( transform, path[1], value ) ) return false;
			auto& edit = ::editsOf( key, &entity );
			if ( first ) edit.transform = before;
			edit.moved = true;
			::describeTransform( entity, key, edit );
			return true;
		}
		if ( path.size() < 2 || path[0] != "metadata" ) return false;
		const limen::stl::vector<limen::stl::string> where( path.begin() + 1, path.end() );
		// a behavior's property, or a member of one; its change handler rebuilds what depends on it
		if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) return ::setDeclared( entity, name, depth, where, value ).empty();
		return false; // undeclared keys don't exist
	}

	void describe( limen::Object& entity, const Key& key, const limen::stl::string& name ) {
		if ( key.id.empty() || !limen::graph::nodeOf( entity ) ) return; // only nodes with an ID keep a delta
		if ( !limen::property::find( entity, name ).property ) return;
		auto delta = ::deltaCopy( key );
		::putProperties( delta, entity, { name } ); // a script's into its unclaimed keys
		::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
	}
	// the delta's transform as loaded, with the position and any changed turn or scale; an offset delta is made absolute
	void describeTransform( limen::Object& entity, const Key& key, const Edits& edit ) {
		using Description = limen::description::Description;
		if ( key.id.empty() || !limen::graph::nodeOf( entity ) || !entity.hasComponent<pod::Transform<>>() ) return; // only nodes with an ID keep a delta
		const auto& transform = entity.getComponent<pod::Transform<>>();
		auto delta = ::deltaCopy( key );
		uint8_t sets = edit.delta ? edit.delta->transformSet : 0;
		delta.transform = edit.delta ? edit.delta->transform : pod::Transform<>{};
		delta.anchor = edit.delta ? edit.delta->anchor : limen::stl::string();
		const bool outright = sets & Description::OFFSET;
		sets &= ~Description::OFFSET;
		delta.transform.position = transform.position;
		sets |= Description::POSITION;
		if ( outright || transform.orientation != edit.transform.orientation ) { delta.transform.orientation = transform.orientation; sets |= Description::ORIENTATION; }
		if ( outright || transform.scale != edit.transform.scale ) { delta.transform.scale = transform.scale; sets |= Description::SCALE; }
		delta.transformSet = sets;
		::setDelta( key, std::make_shared<const Description>( std::move( delta ) ) );
	}
}
#endif
