#include "common.h"

#if LIMEN_USE_IMGUI
// the mapper (M): the scene's .geom map, its tools, picking its elements and dragging them
namespace limen::editor::internal {
	void drawElements();
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl );
	void drawBrush();

	// the mapper: the scene's map is a .geom one of its entities loads, created beside the scene file on the first map edit; edits change the held map, which
	// limen::geom::hold serves in place of its file until saved so a rebuilt entity draws it; each is undoable by the map's bytes before and after
	// a mapped object is its node in the map's graph, by its ID
	limen::stl::vector<uint8_t> bytesOf( const pod::Geom& geom ) { limen::stl::writer w; limen::geom::toStream( geom, w ); return w.data(); }
	limen::Object* findMap() {
		if ( auto* entity = ::inScene( ::mapper.uid ) ) return entity;
		::mapper.uid = 0;
		limen::Object* mapEntity = NULL;
		limen::stl::string file;
		limen::scene::current().process( [&]( limen::Entity* e ) {
			if ( mapEntity || !e ) return;
			auto& object = e->as<limen::Object>();
			for ( const auto& source : limen::graph::sourcesOf( object ) ) if ( limen::string::lowercase( limen::io::extension( source, -1 ) ) == "geom" ) { mapEntity = &object; file = source; return; }
		} );
		if ( !mapEntity ) return NULL;
		::mapper.uid = mapEntity->uid();
		if ( ::mapper.file.empty() || limen::vfs::layoutOf( file ) != limen::vfs::layoutOf( ::mapper.file ) ) {
			// a different map: read from its file
			if ( !::mapper.file.empty() ) limen::geom::hold( ::mapper.file, NULL );
			::mapper.file = file;
			limen::geom::hold( file, NULL );
			::mapper.geom = {};
			limen::geom::read( file, ::mapper.geom );
			::mapper.saved = ::bytesOf( ::mapper.geom );
			::mapper.unsaved = false;
		}
		return mapEntity;
	}
	// the scene's map, created if missing: map.geom beside the scene file (an existing unloaded one is read) and a scene file entity loading it, added undoably
	bool ensureMap( limen::stl::string& why ) {
		if ( ::findMap() ) return true;
		// in the scene's entity file folder, which its asset is read from
		const auto& root = limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.root;
		auto folder = root.empty() ? ::directoryOf( ::sceneFile() ) : root;
		if ( folder.empty() ) { why = "the scene has no folder to put a map in"; return false; }
		if ( folder.back() != '/' ) folder += '/';
		const auto file = folder + "map.geom";
		pod::Geom geom;
		limen::geom::hold( file, NULL );
		const bool there = limen::vfs::exists( file );
		if ( there ) { if ( !limen::geom::read( file, geom ) ) { why = FMT_FORMAT( "{} is there and is not a map", file ); return false; } }
		else if ( !limen::geom::write( file, geom ) ) { why = FMT_FORMAT( "{} could not be written", file ); return false; } // for its entity to load
		limen::description::Builder map;
		map.name( "map" ).prefab( limen::io::resolveURI( "/model.json" ) ).asset( limen::io::resolveURI( "./map.geom", folder ) );
		map.set( "graph.exporter.enabled", false ).set( "graph.baking.enabled", false ); // baked from the World tab's Bake, as an added model is
		for ( const auto& message : map.report().messages ) LIMEN_MSG_WARNING( "the map's entity: {}", message );
		auto* entity = ::add( map.build() );
		if ( !entity ) { if ( !there ) limen::vfs::remove( file ); why = "its entity could not be made"; return false; }
		if ( !there ) { auto& added = ::undos.back(); added.mapBytes.file = file; added.mapBytes.after = ::bytesOf( geom ); }
		const auto sources = limen::graph::sourcesOf( *entity );
		::mapper.file = sources.empty() ? file : sources.front(); // as its description names it, for reloads
		::mapper.uid = entity->uid();
		::mapper.geom = std::move( geom );
		::mapper.saved = ::bytesOf( ::mapper.geom );
		::mapper.unsaved = false;
		return true;
	}
	// reloads the map's graph in place from the held map or its file; its entity may be the scene
	void remakeMap() {
		limen::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL );
		// reselect a selected mapped object, whose node gets a new entity
		if ( auto* chosen = ::selection(); chosen && !::mapper.choosing ) if ( const auto id = ::mappedId( *chosen ) ) { ::mapper.choosing = id; ::mapper.waited = 0; }
		::rebuilds.erase( ::mapper.uid ); // made again here, as it says now
		if ( auto* entity = ::inScene( ::mapper.uid ) ) limen::description::reloadAsset( *entity, ::mapper.file );
	}
	// the model asset a root loads, as its description names it; "" if none
	limen::stl::string graphAssetOf( limen::Object& root ) {
		const auto* origin = limen::description::originOf( root );
		if ( origin && origin->description ) for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) if ( (limen::asset::Type) asset.type == limen::asset::Type::GRAPH ) return asset.uri;
		return "";
	}
	// the roots an import table edit changed, each made again from its model with its layers and tables as they are, once nothing is held; a node selected
	// in one is selected again by its key
	void rebuild() {
		if ( ::rebuilds.empty() || ::open || limen::gui::active() || ::gizmo.active != limen::gizmo::NONE ) return;
		auto* chosen = ::selection();
		const auto key = chosen ? ::keyOf( *chosen ) : Key{};
		for ( const auto uid : std::exchange( ::rebuilds, {} ) ) {
			auto* root = ::inScene( uid );
			const auto uri = root && limen::graph::instanceOf( *root ) ? ::graphAssetOf( *root ) : limen::stl::string();
			if ( uri.empty() ) continue;
			if ( uid == ::handledUid ) ::handledUid = 0; // its joints go with its animator: the next frame asks for the new ones
			if ( uid == ::mapper.uid ) ::remakeMap(); // from its held map
			else limen::description::reloadAsset( *root, uri );
			++::rebuilt;
		}
		if ( chosen && !::selection() && !key.id.empty() ) ::choose( ::entityOf( key ) );
	}
	// applies a map edit, undoable by its bytes before and after; edits in a run of the same `merge` (a dragged field) fold into one; then reloads the map
	limen::stl::string mapMerging; // the run the last edit belongs to
	limen::stl::string mapEdit( const std::function<limen::stl::string()>& change, const char* merge ) {
		limen::stl::string why;
		if ( !::ensureMap( why ) ) return "error: " + why;
		::commit();
		const auto before = ::bytesOf( ::mapper.geom );
		const auto result = change();
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == before ) return result;
		if ( merge && ::mapMerging == merge && ::redos.empty() && !::undos.empty() && ::undos.back().kind == Change::MAPPED && ::undos.back().mapBytes.after == before ) ::undos.back().mapBytes.after = after;
		else {
			Change change_;
			change_.kind = Change::MAPPED;
			change_.mapBytes = { ::mapper.file, before, after };
			::remember( std::move( change_ ) );
			::mapMerging = merge ? merge : "";
		}
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		return result;
	}
	// an undo or redo of a map edit: the map from its bytes
	void mapTo( const limen::stl::string& file, const limen::stl::vector<uint8_t>& bytes ) {
		if ( !::findMap() || limen::vfs::layoutOf( file ) != limen::vfs::layoutOf( ::mapper.file ) ) return;
		pod::Geom geom;
		limen::stl::reader r( bytes.data(), bytes.size() );
		if ( !limen::geom::fromStream( r, geom ) ) return;
		::mapper.geom = std::move( geom );
		::mapper.unsaved = bytes != ::mapper.saved;
		::mapper.chosen.clear(); // element indices may be renumbered
		::remakeMap();
	}
	// a map node's object ID, 0 if not one
	uint32_t mappedId( limen::Object& entity ) {
		limen::Object* owner = NULL; int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return 0;
		auto* map = ::findMap();
		if ( owner != map || !limen::graph::instanceOf( *owner ) ) return 0;
		const auto id = limen::graph::idOf( limen::graph::modelOf( *owner ), index );
		const uint32_t objectId = (uint32_t) std::strtoul( id.c_str(), NULL, 10 );
		return limen::geom::find( ::mapper.geom, objectId ) ? objectId : 0;
	}
	// a mapped object's handle drag ended: its transform under the map's entity goes into the map, not into a node delta
	void commitMapMove( limen::Object& entity ) {
		::mapper.moving = false;
		auto* object = limen::geom::find( ::mapper.geom, ::mappedId( entity ) );
		if ( !object ) return;
		const auto& t = entity.getComponent<pod::Transform<>>();
		object->transform.position = t.position;
		object->transform.orientation = t.orientation;
		object->transform.scale = t.scale;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		limen::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL ); // already drawn there: no reload
	}
	// the first front-facing map face a ray hits, where its node is drawn: object ID (0 none), face, distance along the ray, world normal
	uint32_t mapRay( const pod::Ray& ray, int32_t& face, float& t, pod::Vector3f& normal ) {
		auto* map = ::findMap();
		t = INFINITY;
		if ( !map || !limen::graph::instanceOf( *map ) ) return 0;
		const auto& model = limen::graph::modelOf( *map );
		uint32_t best = 0;
		for ( size_t i = 0, count = model.nodes.size(); i < count; ++i ) {
			auto* node = limen::graph::entityOf( *map, (int32_t) i );
			if ( !node ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) i ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *node );
			const auto inverse = limen::quaternion::inverse( world.orientation );
			const pod::Vector3f origin = limen::quaternion::rotate( inverse, ray.origin - world.position ) / world.scale;
			const pod::Vector3f direction = limen::quaternion::rotate( inverse, ray.direction ) / world.scale; // not normalized, so distances along it are the ray's
			float at = 0;
			const int32_t f = limen::polymesh::pick( object->mesh, origin, direction, &at );
			if ( f < 0 || at >= t ) continue;
			t = at; best = id; face = f;
			normal = limen::vector::normalize( limen::quaternion::rotate( world.orientation, limen::polymesh::normal( object->mesh, f ) / world.scale ) );
		}
		return best;
	}
	// a map material's world size (limen::graph::materialSize); faces name materials from the map's folder
	pod::Vector2f mapMaterialSize( const limen::stl::string& material ) {
		return material.empty() ? pod::Vector2f{ 1, 1 } : limen::graph::materialSize( limen::io::resolveURI( material, limen::io::directory( ::mapper.file ) ) );
	}
	// world-aligned texture mapping at the material's size; the offset includes the object's origin so adjacent faces line up
	void alignToWorld( pod::PolyMesh::Mapping& m, const pod::Vector2f& size, const pod::Vector3f& origin ) {
		m.scale = size;
		m.offset = { limen::vector::dot( origin, m.u ) / size.x, limen::vector::dot( origin, m.v ) / size.y };
	}
	// a grid block with its origin at its base's centre, where the handles turn and scale it, faces in the paint material; a room is a block inside out
	limen::stl::string mapBlock( const pod::Vector3f& lo, const pod::Vector3f& hi, bool room ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			if ( !( hi.x > lo.x && hi.y > lo.y && hi.z > lo.z ) ) return "error: a block has a size each way";
			pod::Geom::Object object;
			object.color = ::mapper.color;
			const pod::Vector3f base = { ( lo.x + hi.x ) * 0.5f, lo.y, ( lo.z + hi.z ) * 0.5f };
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : limen::polymesh::material( object.mesh, ::mapper.material );
			limen::polymesh::box( object.mesh, lo - base, hi - base, material );
			if ( room ) limen::polymesh::flip( object.mesh );
			// textures world-aligned where it is made, at the material's size; they move with it
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) ::alignToWorld( face.mapping, size, base );
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", room ? "room" : "block", mapped );
			return FMT_FORMAT( "{} {} mapped, {:.4g} x {:.4g} x {:.4g} m", room ? "room" : "block", mapped, hi.x - lo.x, hi.y - lo.y, hi.z - lo.z );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	// a prism of an outline on the grid, `height` up, or walls along it (as thick as the amount, else the grid step), its origin the points' centre
	limen::stl::string mapOutline( const limen::stl::vector<pod::Vector3f>& points, bool walls, bool closed, float height, int axis ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			if ( points.size() < ( walls ? 2u : 3u ) || height == 0 ) return walls ? "error: walls are along two points or more, of a height" : "error: a polygon is of three points or more, of a height";
			// built flat in a frame whose up is the plane's normal, then turned into place; in a side ortho view it extends half the height each side of the
			// plane
			const auto toWorld = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ p.y, -p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, -p.z, p.y } : p; };
			const auto toLocal = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ -p.y, p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, p.z, -p.y } : p; };
			pod::Vector3f base = {};
			for ( const auto& p : points ) base = base + p * ( 1.0f / points.size() );
			base[axis] = points[0][axis] - ( axis == 1 ? 0.0f : std::fabs( height ) * 0.5f );
			const float rise = axis == 1 ? height : std::fabs( height );
			pod::Geom::Object object;
			object.color = ::mapper.color;
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : limen::polymesh::material( object.mesh, ::mapper.material );
			limen::stl::vector<pod::Vector3f> local;
			for ( const auto& p : points ) { auto l = toLocal( p - base ); l.y = 0; local.emplace_back( l ); }
			const auto faces = walls ? limen::polymesh::walls( object.mesh, local, closed, ::mapper.amount > 0 ? ::mapper.amount : ::mapper.step, rise, material ) : limen::polymesh::prism( object.mesh, local, { 0, rise, 0 }, material );
			if ( faces.empty() || std::find( faces.begin(), faces.end(), -1 ) != faces.end() ) return walls ? "error: those walls cannot be made (a path that turns back on itself?)" : "error: that polygon cannot be made (one that crosses itself?)";
			if ( axis != 1 ) for ( auto& v : object.mesh.vertices ) v.position = toWorld( v.position );
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) {
				face.mapping = limen::polymesh::mappingOf( limen::polymesh::normal( object.mesh, (int32_t) ( &face - object.mesh.faces.data() ) ) );
				::alignToWorld( face.mapping, size, base );
			}
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", walls ? "walls" : "polygon", mapped );
			return FMT_FORMAT( "{} {} mapped, {} points, {:.4g} m high", walls ? "walls" : "polygon", mapped, points.size(), std::fabs( height ) );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	limen::stl::string mapDelete( uint32_t id ) {
		return ::mapEdit( [&]() -> limen::stl::string {
			auto& objects = ::mapper.geom.objects;
			const auto it = std::find_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == id; } );
			if ( it == objects.end() ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto name = it->name;
			objects.erase( it );
			return FMT_FORMAT( "took {} ({}) out of the map", name, id );
		} );
	}
	// a copy of a mapped object one grid step over
	limen::stl::string mapDuplicate( uint32_t id ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto copy = *object;
			copy.transform.position.x += ::mapper.step;
			mapped = limen::geom::add( ::mapper.geom, std::move( copy ) );
			auto& added = ::mapper.geom.objects.back();
			added.name = FMT_FORMAT( "{}_{}", added.name.empty() ? limen::stl::string( "geom" ) : added.name, mapped );
			return FMT_FORMAT( "{} duplicated as {}", id, mapped );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	// paints faces (none listed: all of the object's) with a material, world-aligned at its size: a material pack or folder, or an image; "" for none
	limen::stl::string mapPaint( uint32_t id, const limen::stl::vector<int32_t>& faces, const limen::stl::string& material ) {
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			for ( const auto face : faces ) if ( face < 0 || face >= (int32_t) mesh.faces.size() || mesh.faces[face].gone ) return FMT_FORMAT( "error: object {} has no face {}", id, face );
			const int32_t index = material.empty() ? -1 : limen::polymesh::material( mesh, material );
			const auto size = ::mapMaterialSize( material );
			size_t painted = 0;
			for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone && ( faces.empty() || std::find( faces.begin(), faces.end(), (int32_t) f ) != faces.end() ) ) {
				mesh.faces[f].material = index;
				::alignToWorld( mesh.faces[f].mapping, size, object->transform.position ); // world-aligned at the material's size
				++painted;
			}
			return FMT_FORMAT( "{} face{} of {} painted with {}", painted, painted == 1 ? "" : "s", id, material.empty() ? limen::stl::string( "none" ) : material );
		} );
	}
	// Map mode on or off; its tab shows while it is on
	void mapMode( bool on ) {
		const bool was = ::mapper.on;
		::mapper.on = on;
		if ( !on ) { ::mapper.block.phase = 0; ::mapper.outline.phase = 0; ::mapper.outline.points.clear(); ::mapper.brush.on = false; ::mapper.cut.on = false; }
		::findMap();
		if ( was != on ) { ::pageToShow = on ? "buildPage" : "scenePage"; ::inspectToShow = on ? "editPage" : "entityPage"; }
	}
	// the mapper's tools, one at a time: 0 none (a click picks), 1 Block, 2 Polygon, 3 Walls, 4 the blend brush, 5 Cut
	void mapTool( int tool ) {
		::mapMode( true );
		::mapper.block.phase = tool == 1 ? 1 : 0;
		::mapper.outline = {};
		if ( tool == 2 || tool == 3 ) { ::mapper.outline.walls = tool == 3; ::mapper.outline.closed = tool == 2; ::mapper.outline.phase = 1; }
		::mapper.brush.on = tool == 4;
		if ( tool == 5 && !::mapper.cut.on ) {
			// across the view at first: facing the level axis nearest the view's right
			const auto right = limen::transform::axes( limen::editor::transformOf( ::orbit ) ).right;
			::mapper.cut.axis = std::fabs( right.x ) >= std::fabs( right.z ) ? 0 : 2;
		}
		::mapper.cut.on = tool == 5;
	}
	int mapToolOf() {
		if ( ::mapper.cut.on ) return 5;
		if ( ::mapper.brush.on ) return 4;
		if ( ::mapper.outline.phase ) return ::mapper.outline.walls ? 3 : 2;
		return ::mapper.block.phase ? 1 : 0;
	}
	// a boolean's two objects: the one selected before (drawn blue) and the one selected now
	bool booleanPair() {
		return ::mapper.on && ::mapper.element == 0 && ::mapper.previous && ::mapper.current && ::mapper.previous != ::mapper.current && limen::geom::find( ::mapper.geom, ::mapper.previous ) && limen::geom::find( ::mapper.geom, ::mapper.current );
	}
	limen::stl::string mapStatus() {
		const char* tools[] = { "none", "block", "block base", "block height", "polygon", "polygon height", "walls", "walls height", "cut" };
		const int tool = ::mapper.cut.on ? 8 : ::mapper.outline.phase ? ( ::mapper.outline.walls ? 6 : 4 ) + ::mapper.outline.phase - 1 : std::clamp( ::mapper.block.phase, 0, 3 );
		const auto& c = ::mapper.color;
		const char* elements[] = { "object", "vertex", "edge", "face" };
		limen::stl::string chosen;
		for ( const auto i : ::mapper.chosen ) chosen += ( chosen.empty() ? "" : "," ) + std::to_string( i );
		return FMT_FORMAT( "mapping={} map={} objects={} unsaved={} step={} height={} amount={} material={} tint={:.3g},{:.3g},{:.3g},{:.3g} tool={} element={} picked={} chosen={}", ::mapper.on, ::mapper.file.empty() ? limen::stl::string( "none" ) : ::mapper.file, ::mapper.geom.objects.size(), ::mapper.unsaved, ::mapper.step, ::mapper.height, ::mapper.amount, ::mapper.material.empty() ? limen::stl::string( "none" ) : ::mapper.material, c.x, c.y, c.z, c.w, tools[tool], elements[std::clamp( ::mapper.element, 0, 3 )], ::mapper.picked, chosen.empty() ? limen::stl::string( "none" ) : chosen );
	}
	// the height a tool draws at under the mouse: a mapped top's, or the ground's (mapper.height), whichever the ray meets first
	template<typename Snap> float groundUnder( const pod::Ray& ray, const Snap& snap ) {
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const bool top = ::mapRay( ray, face, t, normal ) && normal.y > 0.7f;
		const float ground = std::fabs( ray.direction.y ) > 1.0e-6f ? ( ::mapper.height - ray.origin.y ) / ray.direction.y : -1.0f;
		return top && ( ground <= 0.0f || t < ground ) ? snap( ( ray.origin + ray.direction * t ).y ) : ::mapper.height;
	}
	// the mapper's mouse: the Block tool (a press on the grid or a mapped top starts the base, a drag sizes it, the mouse sets the height, a press maps it)
	// and Shift+click painting the face under the mouse (with Ctrl, all its object's faces); true if it took the click
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press ) {
		using namespace limen::inputs::kbm::states;
		auto& block = ::mapper.block;
		const auto ray = ::rayAt( mouse );
		const float step = ::mapper.step;
		const auto snap = [&]( float v ) { return std::round( v / step ) * step; };
		// where the ray meets the plane `axis` = `value`, snapped to the grid on the other two
		const auto onAxis = [&]( int axis, float value, pod::Vector3f& at ) {
			if ( std::fabs( ray.direction[axis] ) < 1.0e-6f ) return false;
			const float t = ( value - ray.origin[axis] ) / ray.direction[axis];
			if ( t <= 0 ) return false;
			at = ray.origin + ray.direction * t;
			for ( int i = 0; i < 3; ++i ) at[i] = i == axis ? value : snap( at[i] );
			return true;
		};
		const auto onPlane = [&]( float y, pod::Vector3f& at ) { return onAxis( 1, y, at ); };
		if ( !::mapper.on ) { block.phase = 0; ::mapper.outline.phase = 0; }
		auto& outline = ::mapper.outline;
		if ( outline.phase == 1 ) {
			// on the first point's plane; the first point on what groundUnder finds; in a side ortho view, the plane through the pivot
			if ( outline.points.empty() ) {
				outline.axis = ::lens.ortho && std::fabs( ray.direction.y ) < 0.7f ? ( std::fabs( ray.direction.x ) > std::fabs( ray.direction.z ) ? 0 : 2 ) : 1;
				const float value = outline.axis != 1 ? snap( ::orbit.pivot[outline.axis] ) : ::groundUnder( ray, snap );
				onAxis( outline.axis, value, outline.at );
			} else onAxis( outline.axis, outline.points[0][outline.axis], outline.at );
			if ( !press || panel ) return true;
			const size_t least = outline.walls ? 2 : 3;
			const auto& first = outline.points.empty() ? outline.at : outline.points[0];
			if ( outline.points.size() >= least && limen::vector::norm( outline.at - first ) < step * 0.5f ) { outline.closed = true; outline.phase = 2; return true; }
			if ( outline.points.empty() || limen::vector::norm( outline.at - outline.points.back() ) >= step * 0.5f ) outline.points.emplace_back( outline.at );
			return true;
		}
		if ( outline.phase == 2 && outline.axis != 1 ) {
			// side views map on ending the points, as deep as the last height
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, outline.axis );
			outline.points.clear();
			outline.phase = 1;
			return true;
		}
		if ( outline.phase == 2 ) {
			pod::Vector3f middle = { 0, outline.points[0].y, 0 };
			for ( const auto& p : outline.points ) { middle.x += p.x / outline.points.size(); middle.z += p.z / outline.points.size(); }
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = limen::vector::dot( up, ray.direction ), c = limen::vector::dot( ray.direction, ray.direction ), d = limen::vector::dot( up, w ), e = limen::vector::dot( ray.direction, w );
			if ( std::fabs( c - b * b ) > 1.0e-6f ) {
				const float s = ( b * e - c * d ) / ( c - b * b );
				outline.height = snap( s );
				if ( std::fabs( outline.height ) < step ) outline.height = s < 0 ? -step : step;
			}
			if ( !press || panel ) return true;
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, 1 );
			outline.points.clear();
			outline.phase = 1; // ready for the next
			return true;
		}
		if ( block.phase == 1 ) {
			// on what groundUnder finds; in a side ortho view, on the plane through the pivot. Where it would start is drawn
			block.axis = ::lens.ortho && std::fabs( ray.direction.y ) < 0.7f ? ( std::fabs( ray.direction.x ) > std::fabs( ray.direction.z ) ? 0 : 2 ) : 1;
			const float value = block.axis != 1 ? snap( ::orbit.pivot[block.axis] ) : ::groundUnder( ray, snap );
			block.aimed = !panel && onAxis( block.axis, value, block.at );
			if ( !press || !block.aimed ) return true;
			block.from = block.at;
			block.to = block.from;
			block.phase = 2;
			return true;
		}
		if ( block.phase == 2 ) {
			pod::Vector3f at;
			if ( onAxis( block.axis, block.from[block.axis], at ) ) block.to = at;
			if ( Mouse1 ) return true;
			bool area = true;
			for ( int i = 0; i < 3; ++i ) if ( i != block.axis && std::fabs( block.to[i] - block.from[i] ) < step * 0.5f ) area = false;
			if ( area && block.axis != 1 ) {
				// drawn from a side: as deep as the last height, centred on its plane
				const float deep = std::max( std::fabs( block.height ), step ), middle = block.from[block.axis];
				pod::Vector3f lo = limen::vector::min( block.from, block.to ), hi = limen::vector::max( block.from, block.to );
				lo[block.axis] = middle - deep * 0.5f; hi[block.axis] = middle + deep * 0.5f;
				::saveStatus = ::mapBlock( lo, hi, false );
				block.phase = 1;
				return true;
			}
			block.phase = area ? 3 : 1;
			return true;
		}
		if ( block.phase == 3 ) {
			// height: where the mouse ray passes nearest the vertical through the base's centre
			const pod::Vector3f middle = { ( block.from.x + block.to.x ) * 0.5f, block.from.y, ( block.from.z + block.to.z ) * 0.5f };
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = limen::vector::dot( up, ray.direction ), c = limen::vector::dot( ray.direction, ray.direction ), d = limen::vector::dot( up, w ), e = limen::vector::dot( ray.direction, w );
			if ( std::fabs( c - b * b ) > 1.0e-6f ) {
				const float s = ( b * e - c * d ) / ( c - b * b );
				block.height = snap( s );
				if ( std::fabs( block.height ) < step ) block.height = s < 0 ? -step : step;
			}
			if ( !press || panel ) return true;
			const float y0 = block.from.y, y1 = block.from.y + block.height;
			const pod::Vector3f lo = { std::min( block.from.x, block.to.x ), std::min( y0, y1 ), std::min( block.from.z, block.to.z ) };
			const pod::Vector3f hi = { std::max( block.from.x, block.to.x ), std::max( y0, y1 ), std::max( block.from.z, block.to.z ) };
			::saveStatus = ::mapBlock( lo, hi, false );
			block.phase = 1; // ready for the next
			return true;
		}
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		if ( !::mapper.on || !press || panel || !shift ) return false;
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const uint32_t id = ::mapRay( ray, face, t, normal );
		if ( !id ) return true;
		::saveStatus = ::mapPaint( id, ctrl ? limen::stl::vector<int32_t>{} : limen::stl::vector<int32_t>{ face }, ::mapper.material );
		return true;
	}
	// the mapper each frame: the tools' previews, and selecting a just-mapped object once its entity is rebuilt
	void mapTick() {
		if ( auto* chosen = ::selection() ) if ( const auto id = ::mappedId( *chosen ); id && id != ::mapper.current ) { ::mapper.previous = ::mapper.current; ::mapper.current = id; }
		if ( ::mapper.choosing ) {
			auto* map = ::inScene( ::mapper.uid );
			if ( ++::mapper.waited > 600 ) ::mapper.choosing = 0; // never rebuilt: give up
			else if ( map && limen::graph::instanceOf( *map ) ) {
				const int32_t index = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", ::mapper.choosing ) );
				if ( auto* rebuilt = limen::graph::entityOf( *map, index ) ) { ::choose( rebuilt ); ::mapper.choosing = 0; }
			}
		}
		::drawElements();
		::drawBrush();
		::drawCut();
		if ( const auto& outline = ::mapper.outline; ::mapper.on && outline.phase ) {
			const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
			const auto& points = outline.points;
			const float rise = outline.phase == 2 ? outline.height : 0.0f;
			const size_t n = points.size();
			for ( size_t i = 0; i + 1 < n || ( outline.phase == 2 && outline.closed && i < n && n > 2 ); ++i ) {
				const auto& a = points[i];
				const auto& b = points[( i + 1 ) % n];
				limen::debug::drawLine( a, b, colour );
				if ( rise != 0 ) { limen::debug::drawLine( a + pod::Vector3f{ 0, rise, 0 }, b + pod::Vector3f{ 0, rise, 0 }, colour ); }
			}
			for ( const auto& p : points ) { if ( rise != 0 ) limen::debug::drawLine( p, p + pod::Vector3f{ 0, rise, 0 }, colour ); }
			if ( outline.phase == 1 ) {
				if ( n ) limen::debug::drawLine( points.back(), outline.at, colour );
				for ( int i = 0; i < 3; ++i ) if ( i != outline.axis ) { pod::Vector3f arm = {}; arm[i] = ::mapper.step * 0.25f; limen::debug::drawLine( outline.at - arm, outline.at + arm, colour ); }
			} else if ( n ) limen::debug::drawText( FMT_FORMAT( "{:.4g} m", std::fabs( rise ) ), points[0] + pod::Vector3f{ 0, rise, 0 }, colour );
		}
		// a boolean's other object, blue
		if ( ::booleanPair() ) if ( const auto* other = limen::geom::find( ::mapper.geom, ::mapper.previous ) ) {
			const auto world = ::worldOfMapped( ::mapper.previous );
			const auto& mesh = other->mesh;
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) limen::debug::drawLine( ::worldAt( world, mesh.vertices[mesh.halves[e * 2 + 1].vertex].position ), ::worldAt( world, mesh.vertices[mesh.halves[e * 2].vertex].position ), { 0.3f, 0.6f, 1.0f, 1 } );
		}
		const auto& block = ::mapper.block;
		if ( ::mapper.on && block.phase == 1 && block.aimed ) {
			const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
			for ( int i = 0; i < 3; ++i ) if ( i != block.axis ) { pod::Vector3f arm = {}; arm[i] = ::mapper.step * 0.5f; limen::debug::drawLine( block.at - arm, block.at + arm, colour ); }
		}
		if ( !::mapper.on || block.phase < 2 ) return;
		const float y1 = block.phase == 3 ? block.from.y + block.height : block.from.y;
		pod::AABB bounds;
		bounds.min = { std::min( block.from.x, block.to.x ), std::min( block.from.y, y1 ), std::min( block.from.z, block.to.z ) };
		bounds.max = { std::max( block.from.x, block.to.x ), std::max( block.from.y, y1 ), std::max( block.from.z, block.to.z ) };
		const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
		::box( bounds, colour );
		limen::debug::drawText( FMT_FORMAT( "{:.4g} x {:.4g} x {:.4g}", bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y, bounds.max.z - bounds.min.z ), bounds.max, colour );
	}
	// Mapping mode's elements: vertices, edges or faces of one mapped object (1, 2, 3; Ctrl+click toggles one), moved by the handles (Shift extrudes faces first)
	// a mapped object's world transform: its node's as drawn, else the map's under the map entity
	pod::Transform<> worldOfMapped( uint32_t id ) {
		pod::Transform<> world;
		if ( const auto* object = limen::geom::find( ::mapper.geom, id ) ) world = object->transform;
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return world;
		const int32_t index = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
		auto* entity = limen::graph::entityOf( *map, index );
		return entity ? ::worldOf( *entity ) : world;
	}
	pod::Vector3f worldAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return world.position + limen::quaternion::rotate( world.orientation, p * world.scale ); }
	pod::Vector3f localAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), p - world.position ) / world.scale; }
	// the selected elements' vertices (edge ends, face corners), each once
	limen::stl::vector<int32_t> chosenVertices( const pod::PolyMesh& mesh ) {
		limen::stl::vector<int32_t> vertices;
		const auto add = [&]( int32_t v ) { if ( v >= 0 && (size_t) v < mesh.vertices.size() && !mesh.vertices[v].gone && std::find( vertices.begin(), vertices.end(), v ) == vertices.end() ) vertices.emplace_back( v ); };
		for ( const auto i : ::mapper.chosen ) {
			if ( ::mapper.element == 1 ) add( i );
			else if ( ::mapper.element == 2 ) { if ( i >= 0 && (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) { add( mesh.halves[i * 2 + 1].vertex ); add( mesh.halves[i * 2].vertex ); } }
			else if ( ::mapper.element == 3 ) for ( const auto v : limen::polymesh::verticesOf( mesh, i ) ) add( v );
		}
		return vertices;
	}
	// drops selected elements that no longer exist (deleted, or the map reloaded)
	void keepChosen() {
		const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		auto& chosen = ::mapper.chosen;
		if ( !object || !::mapper.element ) { chosen.clear(); return; }
		const auto& mesh = object->mesh;
		chosen.erase( std::remove_if( chosen.begin(), chosen.end(), [&]( int32_t i ) {
			if ( i < 0 ) return true;
			if ( ::mapper.element == 1 ) return (size_t) i >= mesh.vertices.size() || mesh.vertices[i].gone;
			if ( ::mapper.element == 2 ) return (size_t) i >= mesh.edges.size() || mesh.edges[i].gone;
			return (size_t) i >= mesh.faces.size() || mesh.faces[i].gone;
		} ), chosen.end() );
	}
	// the selected elements' handle pivot: their vertices' centre, turned with the object in local space
	bool elementPivot( pod::Transform<>& pivot ) {
		::keepChosen();
		const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object || ::mapper.chosen.empty() ) return false;
		const auto vertices = ::chosenVertices( object->mesh );
		if ( vertices.empty() ) return false;
		const auto world = ::worldOfMapped( ::mapper.picked );
		pod::Vector3f sum = { 0, 0, 0 };
		for ( const auto v : vertices ) sum = sum + ::worldAt( world, object->mesh.vertices[v].position );
		pivot = {};
		pivot.position = sum * ( 1.0f / vertices.size() );
		if ( ::gizmo.space == limen::gizmo::Space::LOCAL ) pivot.orientation = world.orientation;
		return true;
	}
	void mapElement( int element ) {
		if ( element != ::mapper.element ) ::mapper.chosen.clear();
		::mapper.element = element;
	}
	// the map element under the mouse: a face by ray, a vertex or edge within a few pixels (the nearer in depth among near ties); its object's ID, 0 if none
	uint32_t elementAt( const pod::Vector2i& mouse, int32_t& index ) {
		index = -1;
		const auto ray = ::rayAt( mouse );
		if ( ::mapper.element == 3 ) {
			float t = 0; pod::Vector3f normal = {}; int32_t face = -1;
			const auto id = ::mapRay( ray, face, t, normal );
			if ( id ) index = face;
			return id;
		}
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return 0;
		const auto& model = limen::graph::modelOf( *map );
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		float best = ( ::mapper.element == 1 ? 10.0f : 6.0f ) * limen::gui::scale(), depth = INFINITY;
		uint32_t hit = 0;
		const auto consider = [&]( float off, float z, uint32_t id, int32_t i ) {
			if ( !( off < best - 1.0f || ( off < best + 1.0f && z < depth ) ) ) return;
			best = std::min( best, off ); depth = z; hit = id; index = i;
		};
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = limen::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *entity );
			const auto& mesh = object->mesh;
			if ( ::mapper.element == 1 ) {
				for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) {
					const auto p = view.project( ::worldAt( world, mesh.vertices[v].position ) );
					if ( p.z > 0 ) consider( std::hypot( p.x - at.x, p.y - at.y ), p.z, id, (int32_t) v );
				}
				continue;
			}
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) {
				const auto a = view.project( ::worldAt( world, mesh.vertices[mesh.halves[e * 2 + 1].vertex].position ) );
				const auto b = view.project( ::worldAt( world, mesh.vertices[mesh.halves[e * 2].vertex].position ) );
				if ( a.z <= 0 || b.z <= 0 ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( at.x - a.x ) * ab.x + ( at.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				consider( std::hypot( a.x + ab.x * t - at.x, a.y + ab.y * t - at.y ), a.z + ( b.z - a.z ) * t, id, (int32_t) e );
			}
		}
		return hit;
	}
	// a click on an element selects it (Ctrl toggles it), and selects its object for the panels
	void pickElement( const pod::Vector2i& mouse, bool add ) {
		int32_t index = -1;
		const uint32_t id = ::elementAt( mouse, index );
		auto& chosen = ::mapper.chosen;
		if ( !id ) { if ( !add ) chosen.clear(); return; }
		if ( id != ::mapper.picked ) { ::mapper.picked = id; chosen.clear(); }
		const auto it = std::find( chosen.begin(), chosen.end(), index );
		if ( !add ) chosen = { index };
		else if ( it != chosen.end() ) chosen.erase( it );
		else chosen.emplace_back( index );
		if ( auto* map = ::findMap(); map && limen::graph::instanceOf( *map ) ) {
			const int32_t node = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
			if ( auto* entity = limen::graph::entityOf( *map, node ) ) ::choose( entity );
		}
	}
	// re-aligns faces' textures to the world for their current facing, keeping their size; extruded walls are made with no facing
	void alignFaces( pod::Geom::Object& object, const limen::stl::vector<int32_t>& faces ) {
		for ( const auto f : faces ) {
			if ( f < 0 || (size_t) f >= object.mesh.faces.size() || object.mesh.faces[f].gone ) continue;
			auto& mapping = object.mesh.faces[f].mapping;
			const auto size = mapping.scale;
			mapping = limen::polymesh::mappingOf( limen::polymesh::normal( object.mesh, f ) );
			::alignToWorld( mapping, size, object.transform.position );
		}
	}
	// element handles pressed: extrudes selected faces by zero first (the drag moves them), records the moving vertices and their positions
	void shapeBegin( const pod::Transform<>& pivot, bool extrude ) {
		::commit();
		auto& shaping = ::mapper.shaping;
		shaping.before = ::mapper.geom;
		::mapper.before = ::bytesOf( ::mapper.geom );
		auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		shaping.walls.clear();
		shaping.extruded = extrude && object && ::mapper.element == 3 && limen::polymesh::extrude( object->mesh, ::mapper.chosen, { 0, 0, 0 }, &shaping.walls );
		shaping.vertices = object ? ::chosenVertices( object->mesh ) : limen::stl::vector<int32_t>{};
		shaping.from.clear();
		for ( const auto v : shaping.vertices ) shaping.from.emplace_back( object->mesh.vertices[v].position );
		// faces whose corners all move: their textures follow with the lock
		shaping.locked.clear();
		if ( object ) for ( size_t f = 0; f < object->mesh.faces.size(); ++f ) if ( !object->mesh.faces[f].gone ) {
			const auto corners = limen::polymesh::verticesOf( object->mesh, (int32_t) f );
			if ( std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( shaping.vertices.begin(), shaping.vertices.end(), v ) != shaping.vertices.end(); } ) ) shaping.locked.emplace_back( (int32_t) f, object->mesh.faces[f].mapping );
		}
		shaping.start = pivot;
		shaping.on = true;
		::warped = {};
	}
	// element handles dragged: moves, turns or scales the vertices about the press pivot; the map is rebuilt on release, the wireframe shows them meanwhile
	void shapeTo( const pod::Transform<>& to ) {
		auto& shaping = ::mapper.shaping;
		auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object ) return;
		const auto world = ::worldOfMapped( ::mapper.picked );
		const auto inverse = limen::quaternion::inverse( shaping.start.orientation );
		for ( size_t i = 0; i < shaping.vertices.size(); ++i ) {
			const auto relative = limen::quaternion::rotate( inverse, ::worldAt( world, shaping.from[i] ) - shaping.start.position ) * ( to.scale / shaping.start.scale );
			object->mesh.vertices[shaping.vertices[i]].position = ::localAt( world, to.position + limen::quaternion::rotate( to.orientation, relative ) );
		}
		// texture lock: a moved or turned face keeps its texture, axes turned and offset shifted with it; scaling keeps its own
		if ( !::mapper.lock || shaping.vertices.empty() || ::gizmo.mode == limen::gizmo::Mode::SIZE ) return;
		const auto turned = limen::quaternion::multiply( limen::quaternion::inverse( world.orientation ), limen::quaternion::multiply( limen::quaternion::multiply( to.orientation, inverse ), world.orientation ) );
		const auto moved = object->mesh.vertices[shaping.vertices[0]].position - limen::quaternion::rotate( turned, shaping.from[0] );
		for ( const auto& [ f, start ] : shaping.locked ) {
			auto& m = object->mesh.faces[f].mapping;
			m = start;
			m.u = limen::quaternion::rotate( turned, start.u );
			m.v = limen::quaternion::rotate( turned, start.v );
			m.offset = { start.offset.x - limen::vector::dot( moved, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), start.offset.y - limen::vector::dot( moved, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
		}
	}
	// element handles released: one undoable change including any extrude, then a rebuild; unmoved, it is all undone (no zero-length extrude is left)
	void endShaping() {
		auto& shaping = ::mapper.shaping;
		shaping.on = false;
		bool moved = false;
		if ( const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ) ) for ( size_t i = 0; i < shaping.vertices.size(); ++i ) moved |= !( object->mesh.vertices[shaping.vertices[i]].position == shaping.from[i] );
		if ( !moved ) { ::mapper.geom = std::move( shaping.before ); shaping.before = {}; return; }
		shaping.before = {};
		if ( auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ); object && shaping.extruded ) ::alignFaces( *object, shaping.walls );
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = shaping.extruded ? FMT_FORMAT( "{} face{} pulled out", ::mapper.chosen.size(), ::mapper.chosen.size() == 1 ? "" : "s" ) : FMT_FORMAT( "{} vert{} moved", shaping.vertices.size(), shaping.vertices.size() == 1 ? "ex" : "ices" );
	}
	// one blend brush dab: vertex paint within its radius toward `target`
	void brushDab( float target ) {
		const auto& brush = ::mapper.brush;
		for ( auto& object : ::mapper.geom.objects ) {
			const auto world = ::worldOfMapped( object.id );
			for ( auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const float off = limen::vector::norm( ::worldAt( world, v.position ) - brush.at );
				if ( off >= brush.radius ) continue;
				v.paint += ( target - v.paint ) * std::min( 1.0f, brush.strength * ( 1.0f - off / brush.radius ) );
			}
		}
	}
	// a stroke released: one undoable change, then a rebuild; the paint draws as vertex alpha
	void endBrushStroke() {
		::mapper.brush.stroking = false;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = "painted";
	}
	// the blend brush's mouse: a press on the map starts a stroke, a dab each frame while held
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl ) {
		using namespace limen::inputs::kbm::states;
		auto& brush = ::mapper.brush;
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const auto ray = ::rayAt( mouse );
		brush.hit = !panel && ::mapRay( ray, face, t, normal ) != 0;
		if ( brush.hit ) { brush.at = ray.origin + ray.direction * t; brush.normal = normal; }
		if ( brush.stroking && !Mouse1 ) { ::endBrushStroke(); return true; }
		if ( press && brush.hit && !brush.stroking ) { ::commit(); ::mapper.before = ::bytesOf( ::mapper.geom ); brush.stroking = true; }
		if ( brush.stroking && brush.hit ) ::brushDab( ctrl ? 0.0f : brush.weight );
		return true;
	}
	// the blend brush ring and nearby vertex paint, dark to orange
	void drawBrush() {
		const auto& brush = ::mapper.brush;
		if ( !::mapper.on || !brush.on ) return;
		const pod::Vector4f ring = brush.stroking ? pod::Vector4f{ 1.0f, 0.6f, 0.1f, 1 } : pod::Vector4f{ 0.9f, 0.9f, 0.95f, 1 };
		if ( brush.hit ) {
			const pod::Vector3f n = limen::vector::normalize( brush.normal ), side = limen::vector::normalize( limen::vector::cross( n, std::fabs( n.y ) < 0.9f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 1, 0, 0 } ) ), up = limen::vector::cross( n, side );
			for ( int i = 0; i < 32; ++i ) {
				const float a = 6.2831853f * i / 32, b = 6.2831853f * ( i + 1 ) / 32;
				limen::debug::drawLine( brush.at + ( side * std::cos( a ) + up * std::sin( a ) ) * brush.radius + n * 0.01f, brush.at + ( side * std::cos( b ) + up * std::sin( b ) ) * brush.radius + n * 0.01f, ring );
			}
		}
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		for ( const auto& object : ::mapper.geom.objects ) {
			const auto world = ::worldOfMapped( object.id );
			for ( const auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const auto p = ::worldAt( world, v.position );
				if ( brush.hit && limen::vector::norm( p - brush.at ) > brush.radius * 3.0f ) continue;
				const auto q = view.project( p );
				if ( q.z <= 0 ) continue;
				const float r = 3.0f;
				limen::gui::rect( { q.x * toGui - r, q.y * toGui - r, r * 2, r * 2 }, pod::Vector4f( { 0.15f + 0.85f * v.paint, 0.15f + 0.45f * v.paint, 0.15f, 1.0f } ) );
			}
		}
	}
	// the mouse in an element mode: the selection's handles, else a click picks (Shift+click paints, as with objects); true if it took the click
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping ) {
		using namespace limen::inputs::kbm::states;
		if ( ::mapper.on && ::mapper.cut.on ) return ::mapCutTool( mouse, panel, press );
		if ( ::mapper.on && ::mapper.brush.on && !::mapper.block.phase && !::mapper.outline.phase ) return ::mapBrush( mouse, panel, press, snapping );
		if ( ::mapper.brush.stroking ) ::endBrushStroke();
		auto& shaping = ::mapper.shaping;
		if ( !::mapper.on || !::mapper.element || ::mapper.block.phase || ::mapper.outline.phase ) {
			if ( shaping.on ) { limen::gizmo::end( ::gizmo ); ::endShaping(); }
			::mapper.hovered = 0;
			return false;
		}
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		if ( shaping.on ) {
			if ( !Mouse1 || ::gizmo.active == limen::gizmo::NONE ) { limen::gizmo::end( ::gizmo ); ::endShaping(); ::warped = {}; return true; }
			::gizmo.snaps[0] = ::mapper.step; // the map grid unless Ctrl is held, as for objects
			::shapeTo( limen::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, !snapping ) );
			const auto jump = limen::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return true;
		}
		if ( ::gizmo.active != limen::gizmo::NONE ) return false; // object handles held across a mode change
		pod::Transform<> pivot;
		const bool handles = !panel && ::elementPivot( pivot );
		if ( handles ) limen::gizmo::hover( ::gizmo, view, pivot, at ); else ::gizmo.hovered = limen::gizmo::NONE;
		// none chosen: the selection's own handles, as outside an element mode (the general path hovers and takes them)
		if ( !handles && !panel ) if ( auto* chosen = ::selection(); chosen && chosen->hasComponent<pod::Transform<>>() ) {
			limen::gizmo::hover( ::gizmo, view, ::worldOf( *chosen ), at );
			if ( ::gizmo.hovered != limen::gizmo::NONE ) return false;
		}
		::mapper.hovered = panel || ::gizmo.hovered != limen::gizmo::NONE ? 0 : ::elementAt( mouse, ::mapper.hover );
		if ( !press || panel ) return true;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		if ( handles && limen::gizmo::begin( ::gizmo, view, pivot, at ) ) { ::shapeBegin( pivot, shift ); return true; }
		if ( shift ) {
			int32_t face = -1; float t = 0; pod::Vector3f normal = {};
			if ( const uint32_t id = ::mapRay( ::rayAt( mouse ), face, t, normal ) ) ::saveStatus = ::mapPaint( id, ctrl ? limen::stl::vector<int32_t>{} : limen::stl::vector<int32_t>{ face }, ::mapper.material );
			return true;
		}
		::pickElement( mouse, ctrl );
		return true;
	}
	// element modes: the map's edges, the picked object's brighter, and over everything its vertices (vertex mode), the selection and the hovered one
	void drawElements() {
		if ( !::mapper.on || !::mapper.element ) return;
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return;
		::keepChosen();
		const auto& model = limen::graph::modelOf( *map );
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		const pod::Vector4f wire = { 0.5f, 0.55f, 0.65f, 1 }, bright = { 0.85f, 0.9f, 1.0f, 1 }, picked = { 1.0f, 0.55f, 0.1f, 1 }, lit = { 1.0f, 0.85f, 0.2f, 1 };
		const auto screen = [&]( const pod::Vector3f& p, pod::Vector2f& out ) { const auto q = view.project( p ); out = { q.x * toGui, q.y * toGui }; return q.z > 0; };
		const auto mark = [&]( const pod::Vector3f& p, float r, const pod::Vector4f& colour ) { pod::Vector2f s; if ( screen( p, s ) ) limen::gui::rect( { s.x - r, s.y - r, r * 2, r * 2 }, colour ); };
		const auto line = [&]( const pod::Vector3f& a, const pod::Vector3f& b, float width, const pod::Vector4f& colour ) { pod::Vector2f s, t; if ( screen( a, s ) && screen( b, t ) ) limen::gui::line( s, t, width, colour ); };
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = limen::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *entity );
			const auto& mesh = object->mesh;
			const auto at = [&]( int32_t v ) { return ::worldAt( world, mesh.vertices[v].position ); };
			const bool mine = id == ::mapper.picked;
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) limen::debug::drawLine( at( mesh.halves[e * 2 + 1].vertex ), at( mesh.halves[e * 2].vertex ), mine ? bright : wire );
			if ( ::mapper.element == 1 && ( mine || id == ::mapper.hovered ) ) for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone && mesh.vertices[v].edge >= 0 ) mark( at( (int32_t) v ), 2.0f, mine ? bright : wire ); // the picked object's, and the hovered one's
			const auto element = [&]( int32_t i, const pod::Vector4f& colour, float size ) {
				if ( i < 0 ) return;
				if ( ::mapper.element == 1 ) { if ( (size_t) i < mesh.vertices.size() && !mesh.vertices[i].gone ) mark( at( i ), size + 1.5f, colour ); }
				else if ( ::mapper.element == 2 ) { if ( (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) line( at( mesh.halves[i * 2 + 1].vertex ), at( mesh.halves[i * 2].vertex ), size, colour ); }
				else {
					const auto corners = limen::polymesh::verticesOf( mesh, i );
					for ( size_t k = 0; k < corners.size(); ++k ) line( at( corners[k] ), at( corners[( k + 1 ) % corners.size()] ), size, colour );
					// filled, see-through: a fan from its middle (in the screen's pixels)
					limen::stl::vector<limen::gui::Vertex> fan;
					limen::stl::vector<uint32_t> indices;
					const pod::Vector4f fill = { colour.x, colour.y, colour.z, size > 2.0f ? 0.45f : 0.2f };
					const auto corner = [&]( const pod::Vector3f& p ) { pod::Vector2f s; if ( !screen( p, s ) ) return false; fan.push_back( { s * limen::gui::scale(), {}, fill } ); return true; };
					bool seen = !corners.empty() && corner( ::worldAt( world, limen::polymesh::center( mesh, i ) ) );
					for ( size_t k = 0; seen && k < corners.size(); ++k ) seen = corner( at( corners[k] ) );
					if ( seen ) {
						for ( uint32_t k = 0; k < (uint32_t) corners.size(); ++k ) indices.insert( indices.end(), { 0, 1 + k, 1 + ( k + 1 ) % (uint32_t) corners.size() } );
						limen::gui::triangles( fan, indices, "", { 0, 0, -1, -1 } );
					}
				}
			};
			if ( id == ::mapper.hovered ) element( ::mapper.hover, lit, 1.5f );
			if ( mine ) for ( const auto i : ::mapper.chosen ) element( i, picked, 2.5f );
		}
	}
}
#endif
