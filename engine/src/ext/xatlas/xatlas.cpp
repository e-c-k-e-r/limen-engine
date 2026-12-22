#if LIMEN_USE_XATLAS
#include <limen/ext/xatlas/xatlas.h>
#include <xatlas/xatlas.h>
#include <limen/utils/memory/memcpy.h>

#define LIMEN_XATLAS_UNWRAP_MULTITHREAD 1

size_t ext::xatlas::unwrap( limen::graph::ImportContext& import ) {
	struct Entry {
		size_t index = 0;
		size_t commandID = 0;
		::xatlas::MeshDecl decl;
	};
	struct Atlas {
		::xatlas::Atlas* pointer = NULL;
		limen::stl::vector<Entry> entries;
		size_t vertexOffset = 0;
	};

	const auto& model = *import.model;
	limen::stl::vector<limen::Mesh> sources(model.meshes.size());

	limen::stl::unordered_map<size_t, Atlas> atlases;
	atlases.reserve(model.meshes.size());

	limen::stl::unordered_map<size_t, size_t> sizesVertex;
	limen::stl::unordered_map<size_t, size_t> sizesIndex;

	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );

	// copy source meshes
	// create mesh decls for passing to xatlas
	for ( auto index = 0; index < model.meshes.size(); ++index ) {
		auto& name = model.meshes[index];
		auto& mesh = resources.meshes[name];
		auto& source = sources[index];

		// all meshes per the importer's `unwrap`, else those whose `meshes.<id>.unwrap` is set
		bool should = import.importer.unwrap == limen::graph::Importer::ALL;
		if ( !should && import.importer.unwrap == limen::graph::Importer::MESHES ) {
			const auto* delta = limen::graph::meshDeltaOf( import, (int32_t) index );
			should = delta && delta->unwrap;
		}
		if ( !should ) continue;

		source = mesh;
		source.updateDescriptor();

		for ( size_t viewIdx = 0; viewIdx < source.buffer_views.size(); ++viewIdx ) {
			const auto& view = source.buffer_views[viewIdx];

			size_t atlasID = 0;
			if ( view.indirectIndex != -1 ) {
				pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data();
				atlasID = drawCommands[view.indirectIndex].auxID;
			}

			auto& atlas = atlases[atlasID];
			auto& entry = atlas.entries.emplace_back();
			entry.index = index;
			entry.commandID = viewIdx;

			auto& decl = entry.decl;
			auto posView = view["position"];
			auto uvView  = view["uv"];
			auto idxView = view["index"];

			LIMEN_ASSERT( posView.valid() && uvView.valid() );

			decl.vertexCount = view.vertex.count;
			decl.vertexPositionData = posView.data(view.vertex.first);
			decl.vertexPositionStride = posView.stride();
			decl.vertexUvData = uvView.data(view.vertex.first);
			decl.vertexUvStride = uvView.stride();

			if ( idxView.valid() ) {
				decl.indexCount = view.index.count;
				decl.indexData = idxView.data(view.index.first);

				switch ( idxView.attribute.descriptor.size ) {
					case 1: LIMEN_EXCEPTION("xatlas does not support 8-bit indices"); break;
					case 2: decl.indexFormat = ::xatlas::IndexFormat::UInt16; break;
					case 4: decl.indexFormat = ::xatlas::IndexFormat::UInt32; break;
					default: LIMEN_EXCEPTION("unsupported index type"); break;
				}
			} else {
				decl.indexCount = 0;
			}
		}
	}

	// the description's `baking.settings`
	const auto& settings = import.importer.xatlas;
	::xatlas::ChartOptions chartOptions{};
	chartOptions.useInputMeshUvs = settings.useInputMeshUvs;
	chartOptions.maxIterations = settings.maxIterations;

	::xatlas::PackOptions packOptions{};
	packOptions.maxChartSize = settings.maxChartSize;
	packOptions.padding = settings.padding;
	packOptions.texelsPerUnit = settings.texelsPerUnit;
	packOptions.bilinear = settings.bilinear;
	packOptions.blockAlign = settings.blockAlign;
	packOptions.bruteForce = settings.bruteForce;
	packOptions.createImage = settings.createImage;
	packOptions.rotateChartsToAxis = settings.rotateChartsToAxis;
	packOptions.rotateCharts = settings.rotateCharts;
	packOptions.resolution = import.importer.page.x;

	// add mesh decls to mesh atlases
	// done after the fact since we'll know the total amount of meshes added
	for ( auto& pair : atlases ) {
		auto& atlas = pair.second;
		if ( !atlas.pointer ) atlas.pointer = ::xatlas::Create();

		for ( auto& entry : atlas.entries ) {
			::xatlas::AddMeshError error = ::xatlas::AddMesh(atlas.pointer, entry.decl, atlas.entries.size());
			if (error != ::xatlas::AddMeshError::Success) {
				::xatlas::Destroy(atlas.pointer);
				LIMEN_EXCEPTION("{}", ::xatlas::StringForEnum(error));
			}
		}
	}

	// pack
#if LIMEN_XATLAS_UNWRAP_MULTITHREAD
	auto tasks = limen::thread::schedule(true);
#else
	auto tasks = limen::thread::schedule(false);
#endif
	for ( auto& pair : atlases ) {
		tasks.queue([&]{
			auto& atlas = pair.second;
			::xatlas::Generate(atlas.pointer, chartOptions, packOptions);
			if ( atlas.pointer->atlasCount > 1 ) LIMEN_MSG_WARNING( "xatlas: a lightmap's charts took {} atlases of {} by {}: they lie over each other in one", atlas.pointer->atlasCount, atlas.pointer->width, atlas.pointer->height );
		});
	}
	limen::thread::execute( tasks );
	// no `baking.resolution`: the size xatlas picked is the page its baker bakes
	if ( !import.importer.page.x ) {
		pod::Vector2ui page = {};
		for ( auto& pair : atlases ) page = { std::max( page.x, (uint32_t) pair.second.pointer->width ), std::max( page.y, (uint32_t) pair.second.pointer->height ) };
		limen::graph::ownModel( import ).lightmaps.page = page;
	}

	for ( auto& pair : atlases ) {
		auto& atlas = pair.second;
		// get vertices size ahead of time
		for ( auto i = 0; i < atlas.pointer->meshCount; ++i ) {
			auto& xmesh = atlas.pointer->meshes[i];
			auto& entry = atlas.entries[i];

			if ( sizesVertex.count(entry.index) == 0 ) sizesVertex[entry.index] = 0;
			if ( sizesIndex.count(entry.index) == 0 ) sizesIndex[entry.index] = 0;

			sizesVertex[entry.index] += xmesh.vertexCount;
			sizesIndex[entry.index] += xmesh.indexCount;
		}
	}

	// resize vertices
	for ( auto i = 0; i < model.meshes.size(); ++i ) {
		auto& name = model.meshes[i];
		auto& mesh = resources.meshes[name];
		auto& source = sources[i];
		if ( source.vertex.count == 0 ) continue;

		if ( sizesVertex[i] != mesh.vertex.count ) {
			mesh.resizeVertices( sizesVertex[i] );
		}
		if ( sizesIndex[i] != mesh.index.count ) {
			mesh.resizeIndices( sizesIndex[i] );
		}
		mesh.updateDescriptor();
	}

	// update vertices count
	for ( auto& pair : atlases ) {
		auto& atlas = pair.second;
		for ( auto i = 0; i < atlas.pointer->meshCount; i++ ) {
			auto& xmesh = atlas.pointer->meshes[i];
			auto& entry = atlas.entries[i];
			auto& name = model.meshes[entry.index];
			auto& mesh = resources.meshes[name];
			auto& source = sources[entry.index];

			if ( source.vertex.count == 0 ) continue;

			source.updateDescriptor();

			// draw commands
			if ( !mesh.indirect.count ) continue;

			auto& primitives = resources.primitives[name];
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data();
			
			auto& primitive = primitives[entry.commandID];
			auto& drawCommand = drawCommands[entry.commandID];

			drawCommand.vertices = xmesh.vertexCount;
			drawCommand.indices = xmesh.indexCount;
		}
	}
	
	// update vertexID offsets for indirect commands
	for ( auto index = 0; index < model.meshes.size(); ++index ) {
		auto& name = model.meshes[index];
		auto& mesh = resources.meshes[name];
		auto& source = sources[index];

		if ( source.vertex.count == 0 ) continue;
		if ( !mesh.indirect.count ) continue;

		auto& primitives = resources.primitives[name];
		pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data();
	
		size_t vertexID = 0;
		size_t indexID = 0;

		for ( auto i = 0; i < mesh.indirect.count; ++i ) {
			auto& primitive = primitives[i];
			auto& drawCommand = drawCommands[i];

			drawCommand.vertexID = vertexID;
			drawCommand.indexID = indexID;
			primitive.drawCommand = drawCommand;

			vertexID += drawCommand.vertices;
			indexID += drawCommand.indices;
		}
	}

	// update vertices
	for ( auto& pair : atlases ) {
		auto& atlas = pair.second;

		for ( auto i = 0; i < atlas.pointer->meshCount; i++ ) {
			auto& xmesh = atlas.pointer->meshes[i];
			auto& entry = atlas.entries[i];

			auto& name = model.meshes[entry.index];
			auto& mesh = resources.meshes[name];
			auto& source = sources[entry.index];

			if ( source.vertex.count == 0 ) continue;

			const auto& srcView = source.buffer_views[entry.commandID];

			size_t dstVertexFirst = 0;
			size_t dstIndexFirst = 0;
			if ( mesh.indirect.count > 0 ) {
				pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data();
				dstVertexFirst = drawCommands[entry.commandID].vertexID;
				dstIndexFirst  = drawCommands[entry.commandID].indexID;
			}

			int stAttributeIndex = -1;
			for ( auto attrIdx = 0; attrIdx < mesh.vertex.attributes.size(); ++attrIdx ) {
				if ( mesh.vertex.attributes[attrIdx].descriptor.name == "st" ) {
					stAttributeIndex = attrIdx;
					break;
				}
			}

			for ( auto j = 0; j < xmesh.vertexCount; ++j ) {
				auto& vertex = xmesh.vertexArray[j];
				uint32_t ref = vertex.xref; // original vertex index

				for ( auto attrIdx = 0; attrIdx < mesh.vertex.attributes.size(); ++attrIdx ) {
					auto srcAttribute = srcView.vertex.attributes[attrIdx];
					auto dstAttribute = mesh.vertex.attributes[attrIdx];

					if ( attrIdx == stAttributeIndex ) {
						// through the mesh's attribute like the others: the draw's view still points at the old place
						auto& st = *(pod::Vector2f*) ( static_cast<uint8_t*>(dstAttribute.pointer) + dstAttribute.stride * (dstVertexFirst + j) );
						st.x = vertex.uv[0] / atlas.pointer->width;
						st.y = vertex.uv[1] / atlas.pointer->height;
					} else {
						uint8_t* dstPtr = static_cast<uint8_t*>(dstAttribute.pointer) + dstAttribute.stride * (dstVertexFirst + j);
						const uint8_t* srcPtr = static_cast<const uint8_t*>(srcAttribute.pointer) + srcAttribute.stride * (srcView.vertex.first + ref);
						limen::stl::memcpy(dstPtr, srcPtr, srcAttribute.descriptor.size);
					}
				}
			}

			if ( mesh.index.count ) {
				limen::Mesh::Attribute indexAttribute = mesh.index.attributes.front();
				uint8_t* dstIndexPtr = static_cast<uint8_t*>(indexAttribute.pointer) + indexAttribute.stride * dstIndexFirst;

				for ( auto idx = 0; idx < xmesh.indexCount; ++idx ) {
					limen::mesh::setIndex(dstIndexPtr, mesh.index.size, idx, xmesh.indexArray[idx]);
				}
			}
			mesh.updateDescriptor();
		}
	}

	// cleanup
	size_t atlasCount = 0;
	for ( auto& pair : atlases ) {
		auto& atlas = pair.second;
		::xatlas::Destroy(atlas.pointer);
		++atlasCount;
	}
	return atlasCount;
}
#endif