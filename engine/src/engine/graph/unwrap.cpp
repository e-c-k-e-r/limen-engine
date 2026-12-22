// a graph's lightmap STs, limen::graph::unwrap: each page's triangles laid out in world space by limen::mesh::unwrap, then each mesh rebuilt with a
// vertex per chart it is on
#include <limen/engine/graph/graph.h>
#include <limen/utils/mesh/unwrap.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/memcpy.h>

namespace {
	// its world matrix, from the first node using it: a mesh drawn in several places gets one set of STs
	pod::Matrix4f worldOf( limen::graph::ImportContext& import, int32_t mesh ) {
		const auto& nodes = import.model->nodes;
		for ( size_t index = 0; index < nodes.size(); ++index ) {
			if ( nodes[index].mesh != mesh ) continue;
			return import.importer.parented ? limen::graph::placeOf( import, (int32_t) index ) : limen::transform::model( limen::graph::localOf( import, (int32_t) index ) );
		}
		return limen::matrix::identity();
	}
	// whether a mesh is laid out: all with the importer's `unwrap`, else per `meshes.<id>.unwrap`
	bool asks( limen::graph::ImportContext& import, size_t index ) {
		if ( import.importer.unwrap == limen::graph::Importer::ALL ) return true;
		if ( import.importer.unwrap == limen::graph::Importer::NONE ) return false;
		const auto* delta = limen::graph::meshDeltaOf( import, (int32_t) index );
		return delta && delta->unwrap;
	}
	int32_t attributeOf( const limen::Mesh& mesh, const char* name ) {
		for ( size_t i = 0; i < mesh.vertex.attributes.size(); ++i ) if ( mesh.vertex.attributes[i].descriptor.name == name ) return (int32_t) i;
		return -1;
	}
}

size_t limen::graph::unwrap( limen::graph::ImportContext& import ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	const auto& model = *import.model;

	// a draw's triangle corners, as its own vertex indices, and where they start in its page
	struct Draw { size_t mesh = 0, view = 0, first = 0; limen::stl::vector<uint32_t> corners; };
	struct Page { limen::stl::vector<pod::Vector3f> corners; limen::stl::vector<Draw> draws; pod::Unwrap result; bool laid = false; };
	limen::stl::map<uint32_t, Page> pages;
	for ( size_t index = 0; index < model.meshes.size(); ++index ) {
		const auto& name = model.meshes[index];
		if ( !asks( import, index ) ) continue;
		auto& mesh = resources.meshes[name];
		if ( attributeOf( mesh, "st" ) < 0 || attributeOf( mesh, "position" ) < 0 ) { LIMEN_MSG_WARNING( "unwrap: {} has no STs to lay out", name ); continue; }
		const int32_t st = attributeOf( mesh, "st" );
		if ( mesh.vertex.attributes[st].descriptor.type != limen::renderer::enums::Type::FLOAT || mesh.vertex.attributes[st].descriptor.components != 2 ) { LIMEN_MSG_WARNING( "unwrap: {}'s STs are not two floats", name ); continue; }
		if ( mesh.topology == limen::mesh::Topology::STRIP ) { LIMEN_MSG_WARNING( "unwrap: {} is of strips", name ); continue; }
		mesh.updateDescriptor();
		// `meshes.<id>.lightmap scale`: texel density relative to the rest, 2 twice as fine; applied by scaling its triangles as laid out
		const auto* delta = limen::graph::meshDeltaOf( import, (int32_t) index );
		const float scale = delta ? delta->lightmapScale : 1.0f;
		const pod::Matrix4f world = limen::matrix::multiply( limen::matrix::scale( limen::matrix::identity(), pod::Vector3f{ scale, scale, scale } ), worldOf( import, (int32_t) index ) );
		const pod::DrawCommand* commands = mesh.indirect.count ? (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data() : NULL;
		for ( size_t v = 0; v < mesh.buffer_views.size(); ++v ) {
			const auto& view = mesh.buffer_views[v];
			const uint32_t page = commands && view.indirectIndex >= 0 ? commands[view.indirectIndex].auxID : 0;
			auto& into = pages[page];
			auto& draw = into.draws.emplace_back();
			draw.mesh = index; draw.view = v; draw.first = into.corners.size() / 3;
			const auto& positions = view["position"];
			const bool indexed = view.has( "index" ) && view["index"].valid() && view.index.count;
			const size_t count = indexed ? view.index.count - view.index.count % 3 : view.vertex.count - view.vertex.count % 3;
			draw.corners.reserve( count );
			for ( size_t i = 0; i < count; ++i ) {
				const uint32_t vertex = indexed ? (uint32_t) limen::mesh::fetchIndex( view, view["index"], i ) : (uint32_t) i;
				draw.corners.emplace_back( vertex );
				into.corners.emplace_back( limen::matrix::multiply( world, limen::mesh::fetchVertex( view, positions, vertex ) ) );
			}
		}
	}
	if ( pages.empty() ) return 0;

	const auto& importer = import.importer;
	pod::Unwrap::Settings settings;
	settings.resolution = importer.page.x ? importer.page.x : limen::graph::Importer::PAGE;
	settings.padding = importer.unwrapping.padding;
	settings.texelsPerUnit = importer.unwrapping.texelsPerUnit;
	settings.angle = importer.unwrapping.angle;

	for ( auto& [id, page] : pages ) {
		page.laid = limen::mesh::unwrap( page.corners, settings, page.result );
		if ( !page.laid ) { LIMEN_MSG_WARNING( "unwrap: lightmap {}'s {} triangles do not fit {} texels a side: its STs are left as they are", id, page.corners.size() / 3, settings.resolution ); continue; }
		LIMEN_MSG_DEBUG( "unwrap: lightmap {}: {} triangles in {} charts at {:.2f} texels a unit, {:.0f}% of it charts, {:.0f}% faces", id, page.corners.size() / 3, page.result.count, page.result.texelsPerUnit, page.result.filled * 100.0f, page.result.covered * 100.0f );
	}

	// each mesh rebuilt: a draw's vertices once per chart they are on, an unlaid draw's as they were, and indices into those
	struct Rebuilt { limen::stl::vector<uint32_t> from; limen::stl::vector<pod::Vector2f> sts; limen::stl::vector<uint32_t> indices; bool laid = false; };
	limen::stl::map<size_t, limen::stl::map<size_t, Rebuilt>> rebuilt; // [mesh][view]
	for ( auto& [id, page] : pages ) for ( const auto& draw : page.draws ) {
		auto& out = rebuilt[draw.mesh][draw.view];
		if ( !page.laid ) continue;
		out.laid = true;
		limen::stl::unordered_map<uint64_t, uint32_t> split;
		for ( size_t i = 0; i < draw.corners.size(); ++i ) {
			const size_t triangle = draw.first + i / 3;
			const uint64_t key = ( (uint64_t) draw.corners[i] << 32 ) | page.result.charts[triangle];
			auto it = split.find( key );
			if ( it == split.end() ) {
				it = split.emplace( key, (uint32_t) out.from.size() ).first;
				out.from.emplace_back( draw.corners[i] );
				out.sts.emplace_back( page.result.sts[draw.first * 3 + i] );
			}
			out.indices.emplace_back( it->second );
		}
	}
	for ( auto& [index, views] : rebuilt ) {
		auto& mesh = resources.meshes[model.meshes[index]];
		const limen::Mesh source = mesh;
		const size_t most = mesh.index.size >= 4 ? SIZE_MAX : ( (size_t) 1 << ( mesh.index.size * 8 ) ) - 1;
		bool fits = true;
		for ( size_t v = 0; v < source.buffer_views.size(); ++v ) {
			auto& out = views[v];
			if ( out.laid ) { if ( out.from.size() > most ) fits = false; continue; }
			// as it was
			const auto& view = source.buffer_views[v];
			const bool indexed = view.has( "index" ) && view["index"].valid() && view.index.count;
			for ( size_t i = 0; i < view.vertex.count; ++i ) out.from.emplace_back( (uint32_t) i );
			if ( indexed ) for ( size_t i = 0; i < view.index.count; ++i ) out.indices.emplace_back( (uint32_t) limen::mesh::fetchIndex( view, view["index"], i ) );
		}
		if ( !mesh.index.size ) { LIMEN_MSG_WARNING( "unwrap: {} has no indices to make its charts' vertices of: its STs are left as they are", model.meshes[index] ); continue; }
		if ( !fits ) { LIMEN_MSG_WARNING( "unwrap: {}'s charts need more vertices than its indices can say: its STs are left as they are", model.meshes[index] ); continue; }

		size_t vertices = 0, indices = 0;
		for ( size_t v = 0; v < source.buffer_views.size(); ++v ) { vertices += views[v].from.size(); indices += views[v].indices.size(); }
		mesh.resizeVertices( vertices );
		mesh.resizeIndices( indices );
		if ( mesh.indirect.count ) {
			auto* commands = (pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
			auto& primitives = resources.primitives[model.meshes[index]];
			size_t vertexID = 0, indexID = 0;
			for ( size_t v = 0; v < source.buffer_views.size(); ++v ) {
				const int32_t c = source.buffer_views[v].indirectIndex;
				if ( c < 0 ) continue;
				commands[c].vertexID = vertexID; commands[c].vertices = views[v].from.size();
				commands[c].indexID = indexID; commands[c].indices = views[v].indices.size();
				if ( c < (int32_t) primitives.size() ) primitives[c].drawCommand = commands[c];
				vertexID += views[v].from.size(); indexID += views[v].indices.size();
			}
		}
		mesh.updateDescriptor();

		const int32_t st = attributeOf( mesh, "st" );
		size_t vertexAt = 0, indexAt = 0;
		for ( size_t v = 0; v < source.buffer_views.size(); ++v ) {
			const auto& from = source.buffer_views[v];
			const auto& out = views[v];
			for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
				const auto& src = source.vertex.attributes[a];
				const auto& dst = mesh.vertex.attributes[a];
				for ( size_t i = 0; i < out.from.size(); ++i ) limen::stl::memcpy( dst.pointer + dst.stride * ( vertexAt + i ), src.pointer + src.stride * ( from.vertex.first + out.from[i] ), src.descriptor.size );
			}
			if ( out.laid ) {
				const auto& dst = mesh.vertex.attributes[st];
				for ( size_t i = 0; i < out.sts.size(); ++i ) *(pod::Vector2f*) ( dst.pointer + dst.stride * ( vertexAt + i ) ) = out.sts[i];
			}
			uint8_t* at = mesh.index.attributes.front().pointer + mesh.index.attributes.front().stride * indexAt;
			for ( size_t i = 0; i < out.indices.size(); ++i ) limen::mesh::setIndex( at, mesh.index.size, i, out.indices[i] );
			vertexAt += out.from.size(); indexAt += out.indices.size();
		}
		mesh.updateDescriptor();
	}
	size_t laid = 0;
	for ( auto& [id, page] : pages ) laid += page.laid;
	return laid;
}
