// an instance root's listed regions as a map and the nodes in each, see limen/engine/region/graph.h
#include <limen/engine/region/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/init/init.h>

#include <algorithm>

const limen::property::Table& limen::region::Outline::Portal::properties() {
	using Self = limen::region::Outline::Portal;
	static const auto table = limen::property::table<Self>( "portal", {
		LIMEN_PROPERTY( to, "to", "region" ),
		LIMEN_PROPERTY( at, "at", "where" ),
		LIMEN_PROPERTY( radius, "radius", "radius; < 0 = none" ),
	} );
	return table;
}
const limen::property::Table& limen::region::Outline::properties() {
	using Self = limen::region::Outline;
	static const auto table = limen::property::table<Self>( "region", {
		LIMEN_PROPERTY( id, "id", "ID" ),
		LIMEN_PROPERTY( bounded, "bounded", "a box" ),
		LIMEN_PROPERTY( min, "min", "box min" ),
		LIMEN_PROPERTY( max, "max", "box max" ),
		LIMEN_PROPERTY( parts, "parts", "boxes its box is the union of, min then max; none = its box" ),
		LIMEN_PROPERTY( anchored, "anchored", "a place" ),
		LIMEN_PROPERTY( anchor, "anchor", "place" ),
		LIMEN_PROPERTY( visible, "visible", "regions seen, runs [ first, last ]" ),
		LIMEN_PROPERTY( node, "node", "node that is it; -1 = none" ),
		LIMEN_PROPERTY( members, "members", "nodes in it" ),
		LIMEN_PROPERTY( portals, "portals", "portals" ),
	} );
	return table;
}
const limen::property::Table& limen::region::Layout::properties() {
	using Self = limen::region::Layout;
	static const auto table = limen::property::table<Self>( "region layout", {
		LIMEN_PROPERTY( regions, "regions.list", "regions it is cut into" ),
		LIMEN_PROPERTY( chunks, "regions.chunks", "regions of each world chunk" ),
	} );
	return table;
}

namespace {
	// path only: read from the graph's layers
	static limen::init::Registration regionLayout( []{ limen::property::bind( { &limen::region::Layout::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );

	// cells along x, y, z of the importer's `grid.size`, 0 0 0 for none
	pod::Vector3ui gridOf( const limen::Object& root ) {
		const auto* importer = root.getComponentPointer<limen::graph::Importer>();
		const auto size = importer ? importer->grid.size : pod::Vector3ui{ 0, 0, 0 };
		return size.x || size.y || size.z ? limen::vector::max( size, pod::Vector3ui{ 1, 1, 1 } ) : pod::Vector3ui{ 0, 0, 0 };
	}

	// a graph cut by a grid with no regions of its own: a region per occupied cell, a top-level node and its subtree placed by its drawn centre,
	// else its origin; the world belongs to none but its draws mark the cells they overlap
	void gridRegions( limen::Object& root, limen::region::RootRegions& out ) {
		const auto divisions = ::gridOf( root );
		if ( divisions.x == 0 || divisions.x * divisions.y * divisions.z <= 1 ) return;
		const auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( root ).primitives;
		const auto& model = limen::graph::modelOf( root );
		const int32_t world = model.world;
		const auto boxOf = [&]( const pod::Node& node ) {
			limen::region::Bounds box;
			const auto placed = limen::graph::placeOf( model, (int32_t) ( &node - model.nodes.data() ) );
			if ( 0 <= node.mesh && node.mesh < (int32_t) model.meshes.size() ) {
				auto found = primitives.map.find( model.meshes[node.mesh] );
				if ( found != primitives.map.end() ) for ( auto& primitive : found->second ) {
					const auto& bounds = primitive.instance.bounds;
					if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
					for ( int corner = 0; corner < 8; ++corner ) box.add( limen::matrix::multiply( placed, pod::Vector3f{ corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z }, 1.0f ) );
				}
			}
			if ( !box.valid ) box.add( limen::matrix::multiply( placed, pod::Vector3f{}, 1.0f ) );
			return box;
		};
		limen::region::Bounds whole;
		limen::stl::vector<limen::region::Bounds> boxes( model.nodes.size() );
		for ( size_t index = 0; index < model.nodes.size(); ++index ) {
			boxes[index] = boxOf( model.nodes[index] );
			whole.add( boxes[index].lo ); whole.add( boxes[index].hi );
		}
		if ( !whole.valid ) return;
		const pod::Vector3f span = limen::vector::max( whole.hi - whole.lo, pod::Vector3f{ 1.0e-4f, 1.0e-4f, 1.0e-4f } );
		const auto cellOf = [&]( const pod::Vector3f& at ) {
			uint32_t c[3];
			for ( int k = 0; k < 3; ++k ) c[k] = std::min<uint32_t>( divisions[k] - 1, (uint32_t) std::max( 0.0f, ( at[k] - whole.lo[k] ) / span[k] * divisions[k] ) );
			return pod::Vector3ui{ c[0], c[1], c[2] };
		};
		const auto regionAt = [&]( const pod::Vector3ui& c ) {
			const uint64_t key = c.x + (uint64_t) divisions.x * ( c.y + (uint64_t) divisions.y * c.z );
			if ( const auto id = out.map.find( key ); id != limen::region::NONE ) return id;
			limen::region::Region region;
			for ( int k = 0; k < 3; ++k ) { region.bounds.lo[k] = whole.lo[k] + span[k] * c[k] / divisions[k]; region.bounds.hi[k] = whole.lo[k] + span[k] * ( c[k] + 1 ) / divisions[k]; }
			region.bounds.valid = true;
			region.anchor = region.center();
			const auto id = out.map.ensure( key, region );
			out.node.push_back( -1 );
			out.members.emplace_back();
			return id;
		};
		// the cells the world's draws overlap
		if ( 0 <= world && world < (int32_t) model.nodes.size() && 0 <= model.nodes[world].mesh && model.nodes[world].mesh < (int32_t) model.meshes.size() ) {
			auto found = primitives.map.find( model.meshes[model.nodes[world].mesh] );
			const auto placed = limen::graph::placeOf( model, world );
			if ( found != primitives.map.end() ) for ( auto& primitive : found->second ) {
				const auto& bounds = primitive.instance.bounds;
				if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
				regionAt( cellOf( limen::matrix::multiply( placed, ( bounds.min + bounds.max ) * 0.5f, 1.0f ) ) );
			}
		}
		for ( size_t index = 0; index < model.nodes.size(); ++index ) {
			const auto& node = model.nodes[index];
			if ( node.parent >= 0 || (int32_t) index == world || out.regionOf[index] != limen::region::NONE ) continue;
			const auto id = regionAt( cellOf( ( boxes[index].lo + boxes[index].hi ) * 0.5f ) );
			limen::stl::vector<int32_t> stack{ (int32_t) index };
			while ( !stack.empty() ) {
				const int32_t at = stack.back(); stack.pop_back();
				if ( at < 0 || at >= (int32_t) model.nodes.size() || out.regionOf[at] != limen::region::NONE ) continue;
				out.regionOf[at] = id;
				out.members[id].push_back( at );
				for ( int32_t child : model.nodes[at].children ) stack.push_back( child );
			}
		}
		for ( auto& members : out.members ) std::sort( members.begin(), members.end() );
	}
}

size_t limen::region::fromRoot( limen::Object& root, RootRegions& out ) {
	out = RootRegions{};
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	out.regionOf.assign( nodes.size(), NONE );

	// the importer's listed regions: a node with its subtree, or a level not cut by nodes such as a bsp's clusters, plus their member nodes
	limen::region::Layout layout;
	limen::description::load( limen::graph::layersOf( root ), limen::region::Layout::properties(), &layout );
	out.chunks = std::move( layout.chunks );
	limen::stl::vector<std::pair<Id, const limen::region::Outline*>> listed;
	for ( const auto& outline : layout.regions ) {
		Region region;
		if ( outline.bounded ) {
			region.bounds.lo = outline.min; region.bounds.hi = outline.max;
			for ( size_t i = 0; i < 3; ++i ) if ( region.bounds.lo[i] > region.bounds.hi[i] ) std::swap( region.bounds.lo[i], region.bounds.hi[i] );
			region.bounds.valid = true;
			region.anchor = region.center();
			for ( size_t k = 0; k + 1 < outline.parts.size(); k += 2 ) {
				Bounds part;
				part.add( outline.parts[k] ); part.add( outline.parts[k + 1] );
				region.parts.push_back( part );
			}
		} else if ( outline.anchored ) region.anchor = outline.anchor;
		else continue;
		const uint64_t key = (uint64_t) outline.id;
		if ( out.map.find( key ) != NONE ) continue;
		const Id id = out.map.ensure( key, region );
		const bool noded = 0 <= outline.node && outline.node < (int32_t) nodes.size();
		out.node.push_back( noded ? outline.node : -1 );
		out.members.emplace_back();
		if ( noded ) out.regionOf[outline.node] = id;
		listed.emplace_back( id, &outline );
	}
	// what each sees: runs of ids, [first, last]
	for ( auto& [id, outline] : listed ) for ( const auto& [ first, last ] : outline->visible ) for ( int64_t key = first; key <= last; ++key ) out.map.see( id, out.map.find( (uint64_t) key ) );

	// a region node's subtree is in it, up to a nested region node
	for ( Id id = 0; id < out.map.size(); ++id ) {
		if ( out.node[id] < 0 ) continue;
		limen::stl::vector<int32_t> stack( nodes[out.node[id]].children.begin(), nodes[out.node[id]].children.end() );
		while ( !stack.empty() ) {
			const int32_t child = stack.back(); stack.pop_back();
			if ( child < 0 || child >= (int32_t) nodes.size() || out.regionOf[child] != NONE ) continue;
			out.regionOf[child] = id;
			out.members[id].push_back( child );
			for ( int32_t grandchild : nodes[child].children ) stack.push_back( grandchild );
		}
	}
	// listed member nodes and their subtrees
	for ( auto& [id, outline] : listed ) for ( const int32_t member : outline->members ) {
		limen::stl::vector<int32_t> stack{ member };
		while ( !stack.empty() ) {
			const int32_t node = stack.back(); stack.pop_back();
			if ( node < 0 || node >= (int32_t) nodes.size() || out.regionOf[node] != NONE ) continue;
			out.regionOf[node] = id;
			out.members[id].push_back( node );
			for ( int32_t child : nodes[node].children ) stack.push_back( child );
		}
	}
	for ( auto& members : out.members ) std::sort( members.begin(), members.end() );

	// the portals, once every region is there to be named
	limen::stl::vector<std::pair<Id, Id>> links;
	for ( auto& [id, region] : listed ) for ( const auto& portal : region->portals ) {
		const Id to = out.map.find( (uint64_t) portal.to );
		if ( to == NONE ) { ++out.unresolved; continue; }
		links.emplace_back( id, to );
		if ( limen::vector::isValid( portal.at ) ) out.map.link( id, to, portal.at, portal.radius );
		else out.map.link( id, to );
	}
	std::sort( links.begin(), links.end() );
	for ( auto& [from, to] : links ) if ( !std::binary_search( links.begin(), links.end(), std::make_pair( to, from ) ) ) ++out.oneSided;

	// no regions of its own: its grid's cells, when it is cut by one
	if ( out.map.size() == 0 ) ::gridRegions( root, out );
	return out.map.size();
}
