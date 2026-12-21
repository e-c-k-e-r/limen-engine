// a graph's listed regions as a map and the nodes in each, see uf/engine/region/graph.h
#include <uf/engine/region/graph.h>
#include <uf/engine/description/description.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

const uf::property::Table& uf::region::Outline::Portal::properties() {
	using Self = uf::region::Outline::Portal;
	static const auto table = uf::property::table<Self>( "portal", {
		UF_PROPERTY( to, "to", "region" ),
		UF_PROPERTY( at, "at", "where" ),
		UF_PROPERTY( radius, "radius", "radius; < 0 = none" ),
	} );
	return table;
}
const uf::property::Table& uf::region::Outline::properties() {
	using Self = uf::region::Outline;
	static const auto table = uf::property::table<Self>( "region", {
		UF_PROPERTY( id, "id", "ID" ),
		UF_PROPERTY( bounded, "bounded", "a box" ),
		UF_PROPERTY( min, "min", "box min" ),
		UF_PROPERTY( max, "max", "box max" ),
		UF_PROPERTY( anchored, "anchored", "a place" ),
		UF_PROPERTY( anchor, "anchor", "place" ),
		UF_PROPERTY( visible, "visible", "regions seen, runs [ first, last ]" ),
		UF_PROPERTY( node, "node", "node that is it; -1 = none" ),
		UF_PROPERTY( members, "members", "nodes in it" ),
		UF_PROPERTY( portals, "portals", "portals" ),
	} );
	return table;
}
const uf::property::Table& uf::region::Layout::properties() {
	using Self = uf::region::Layout;
	static const auto table = uf::property::table<Self>( "region layout", {
		UF_PROPERTY( regions, "regions.list", "regions it is cut into" ),
		UF_PROPERTY( chunks, "regions.chunks", "regions of each world chunk" ),
	} );
	return table;
}

namespace {
	// path only: read from the graph's layers
	static uf::StaticInitialization regionLayout( []{ uf::property::bind( { &uf::region::Layout::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ); } );

	// cells along x, y, z of the importer's `grid.size`, 0 0 0 for none
	pod::Vector3ui gridOf( const uf::Object& root ) {
		const auto* importer = root.getComponentPointer<uf::graph::Importer>();
		const auto size = importer ? importer->grid.size : pod::Vector3ui{ 0, 0, 0 };
		return size.x || size.y || size.z ? uf::vector::max( size, pod::Vector3ui{ 1, 1, 1 } ) : pod::Vector3ui{ 0, 0, 0 };
	}

	// a graph cut by a grid with no regions of its own: a region per occupied cell, a top-level node and its subtree placed by its drawn centre,
	// else its origin; the world belongs to none but its draws mark the cells they overlap
	void gridRegions( uf::Object& root, uf::region::GraphRegions& out ) {
		const auto divisions = ::gridOf( root );
		if ( divisions.x == 0 || divisions.x * divisions.y * divisions.z <= 1 ) return;
		const auto& primitives = uf::graph::ofHolder<uf::graph::Resources>( root ).primitives;
		const auto& graphModel = uf::graph::modelOf( root );
		const int32_t world = graphModel.world;
		const auto boxOf = [&]( const pod::Node& node ) {
			uf::region::Bounds box;
			const auto model = uf::graph::placeOf( graphModel, (int32_t) ( &node - graphModel.nodes.data() ) );
			if ( 0 <= node.mesh && node.mesh < (int32_t) graphModel.primitives.size() ) {
				auto found = primitives.map.find( graphModel.primitives[node.mesh] );
				if ( found != primitives.map.end() ) for ( auto& primitive : found->second ) {
					const auto& bounds = primitive.instance.bounds;
					if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
					for ( int corner = 0; corner < 8; ++corner ) box.add( uf::matrix::multiply( model, pod::Vector3f{ corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z }, 1.0f ) );
				}
			}
			if ( !box.valid ) box.add( uf::matrix::multiply( model, pod::Vector3f{}, 1.0f ) );
			return box;
		};
		uf::region::Bounds whole;
		uf::stl::vector<uf::region::Bounds> boxes( graphModel.nodes.size() );
		for ( size_t index = 0; index < graphModel.nodes.size(); ++index ) {
			boxes[index] = boxOf( graphModel.nodes[index] );
			whole.add( boxes[index].lo ); whole.add( boxes[index].hi );
		}
		if ( !whole.valid ) return;
		const pod::Vector3f span = uf::vector::max( whole.hi - whole.lo, pod::Vector3f{ 1.0e-4f, 1.0e-4f, 1.0e-4f } );
		const auto cellOf = [&]( const pod::Vector3f& at ) {
			uint32_t c[3];
			for ( int k = 0; k < 3; ++k ) c[k] = std::min<uint32_t>( divisions[k] - 1, (uint32_t) std::max( 0.0f, ( at[k] - whole.lo[k] ) / span[k] * divisions[k] ) );
			return pod::Vector3ui{ c[0], c[1], c[2] };
		};
		const auto regionAt = [&]( const pod::Vector3ui& c ) {
			const uint64_t key = c.x + (uint64_t) divisions.x * ( c.y + (uint64_t) divisions.y * c.z );
			if ( const auto id = out.map.find( key ); id != uf::region::NONE ) return id;
			uf::region::Region region;
			for ( int k = 0; k < 3; ++k ) { region.bounds.lo[k] = whole.lo[k] + span[k] * c[k] / divisions[k]; region.bounds.hi[k] = whole.lo[k] + span[k] * ( c[k] + 1 ) / divisions[k]; }
			region.bounds.valid = true;
			region.anchor = region.center();
			const auto id = out.map.ensure( key, region );
			out.node.push_back( -1 );
			out.members.emplace_back();
			return id;
		};
		// the cells the world's draws overlap
		if ( 0 <= world && world < (int32_t) graphModel.nodes.size() && 0 <= graphModel.nodes[world].mesh && graphModel.nodes[world].mesh < (int32_t) graphModel.primitives.size() ) {
			auto found = primitives.map.find( graphModel.primitives[graphModel.nodes[world].mesh] );
			const auto model = uf::graph::placeOf( graphModel, world );
			if ( found != primitives.map.end() ) for ( auto& primitive : found->second ) {
				const auto& bounds = primitive.instance.bounds;
				if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
				regionAt( cellOf( uf::matrix::multiply( model, ( bounds.min + bounds.max ) * 0.5f, 1.0f ) ) );
			}
		}
		for ( size_t index = 0; index < graphModel.nodes.size(); ++index ) {
			const auto& node = graphModel.nodes[index];
			if ( node.parent >= 0 || (int32_t) index == world || out.regionOf[index] != uf::region::NONE ) continue;
			const auto id = regionAt( cellOf( ( boxes[index].lo + boxes[index].hi ) * 0.5f ) );
			uf::stl::vector<int32_t> stack{ (int32_t) index };
			while ( !stack.empty() ) {
				const int32_t at = stack.back(); stack.pop_back();
				if ( at < 0 || at >= (int32_t) graphModel.nodes.size() || out.regionOf[at] != uf::region::NONE ) continue;
				out.regionOf[at] = id;
				out.members[id].push_back( at );
				for ( int32_t child : graphModel.nodes[at].children ) stack.push_back( child );
			}
		}
		for ( auto& members : out.members ) std::sort( members.begin(), members.end() );
	}
}

size_t uf::region::fromGraph( uf::Object& root, GraphRegions& out ) {
	out = GraphRegions{};
	const auto& nodes = uf::graph::modelOf( root ).nodes;
	out.regionOf.assign( nodes.size(), NONE );

	// the importer's listed regions: a node with its subtree, or a level not cut by nodes such as a bsp's clusters, plus their member nodes
	uf::region::Layout layout;
	uf::description::load( uf::graph::layersOf( root ), uf::region::Layout::properties(), &layout );
	out.chunks = std::move( layout.chunks );
	uf::stl::vector<std::pair<Id, const uf::region::Outline*>> listed;
	for ( const auto& outline : layout.regions ) {
		Region region;
		if ( outline.bounded ) {
			region.bounds.lo = outline.min; region.bounds.hi = outline.max;
			for ( size_t i = 0; i < 3; ++i ) if ( region.bounds.lo[i] > region.bounds.hi[i] ) std::swap( region.bounds.lo[i], region.bounds.hi[i] );
			region.bounds.valid = true;
			region.anchor = region.center();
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
		uf::stl::vector<int32_t> stack( nodes[out.node[id]].children.begin(), nodes[out.node[id]].children.end() );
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
		uf::stl::vector<int32_t> stack{ member };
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
	uf::stl::vector<std::pair<Id, Id>> links;
	for ( auto& [id, region] : listed ) for ( const auto& portal : region->portals ) {
		const Id to = out.map.find( (uint64_t) portal.to );
		if ( to == NONE ) { ++out.unresolved; continue; }
		links.emplace_back( id, to );
		if ( uf::vector::isValid( portal.at ) ) out.map.link( id, to, portal.at, portal.radius );
		else out.map.link( id, to );
	}
	std::sort( links.begin(), links.end() );
	for ( auto& [from, to] : links ) if ( !std::binary_search( links.begin(), links.end(), std::make_pair( to, from ) ) ) ++out.oneSided;

	// no regions of its own: its grid's cells, when it is cut by one
	if ( out.map.size() == 0 ) ::gridRegions( root, out );
	return out.map.size();
}
