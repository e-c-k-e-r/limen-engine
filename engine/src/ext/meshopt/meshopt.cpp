#include <limen/ext/meshopt/meshopt.h>

#if LIMEN_USE_MESHOPT
#include <meshoptimizer.h>
#include <cfloat>

namespace {
	typedef unsigned int Index; // (meshopt's: on the SH4 uint32_t is unsigned long)
	uint32_t readIndex(const uint8_t* ptr, size_t index, size_t size) {
		switch (size) {
			case 1: return ((const uint8_t*)ptr)[index];
			case 2: return ((const uint16_t*)ptr)[index];
			case 4: return ((const uint32_t*)ptr)[index];
			default: return 0;
		}
	}
	void writeIndex(uint8_t* ptr, size_t index, size_t size, uint32_t value) {
		switch (size) {
			case 1: ((uint8_t*)ptr)[index]  = (uint8_t)value; break;
			case 2: ((uint16_t*)ptr)[index] = (uint16_t)value; break;
			case 4: ((uint32_t*)ptr)[index] = (uint32_t)value; break;
		}
	}
}

bool ext::meshopt::optimize( limen::Mesh& mesh, float simplify, size_t o, bool verbose ) {
	if ( o == 0 ) {
		return false; // true, since theres no error technically?
	}
	mesh.updateDescriptor();

	const auto& views = mesh.buffer_views;
	if ( views.empty() ) return false;

	pod::DrawCommand* drawCommands = mesh.indirect.count > 0 ? (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data() : nullptr;
	const uint8_t* srcIndexData = mesh.index.count > 0 ? mesh.getBuffer(mesh.index).data() : nullptr;

	limen::stl::vector<uint32_t> outIndices;
	limen::stl::vector<limen::stl::vector<uint8_t>> outVertices(mesh.vertex.attributes.size());

	limen::Mesh::Attribute positionAttribute;
	for ( auto& attr : mesh.vertex.attributes ) if ( attr.descriptor.name == "position" ) positionAttribute = attr;

	for ( size_t viewIdx = 0; viewIdx < views.size(); ++viewIdx ) {
		const auto& view = views[viewIdx];
		uint32_t cmdIdx = view.indirectIndex;

		uint32_t srcVertexOffset = view.vertex.first;
		uint32_t srcVertexCount  = view.vertex.count;
		uint32_t srcIndexOffset  = view.index.first;
		uint32_t srcIndexCount   = view.index.count;

		if ( srcIndexCount == 0 ) continue;

		// retrieve indices
		limen::stl::vector<Index> localIndices(srcIndexCount);
		if ( srcIndexData ) {
			for ( size_t i = 0; i < srcIndexCount; ++i ) {
				localIndices[i] = readIndex(srcIndexData, srcIndexOffset + i, mesh.index.size);
			}
		} else {
			for ( size_t i = 0; i < srcIndexCount; ++i ) localIndices[i] = i;
		}

		// setup streams
		limen::stl::vector<meshopt_Stream> streams;
		for ( auto& attr : mesh.vertex.attributes ) {
			const uint8_t* basePtr = (const uint8_t*)attr.pointer + srcVertexOffset * attr.stride;
			streams.emplace_back(meshopt_Stream{ basePtr, attr.descriptor.size, attr.stride });
		}

		// deduplicate vertices
		limen::stl::vector<Index> remap(srcVertexCount);
		size_t uniqueVertices = meshopt_generateVertexRemapMulti(
			remap.data(), localIndices.data(), srcIndexCount,
			srcVertexCount, streams.data(), streams.size()
		);
		meshopt_remapIndexBuffer(localIndices.data(), localIndices.data(), srcIndexCount, remap.data());

		// copy position data
		limen::stl::vector<uint8_t> tempPositions(uniqueVertices * positionAttribute.stride);
		const uint8_t* srcPositions = (const uint8_t*)positionAttribute.pointer + srcVertexOffset * positionAttribute.stride;
		meshopt_remapVertexBuffer(tempPositions.data(), srcPositions, srcVertexCount, positionAttribute.stride, remap.data());

		// optimize cache + overdray
		meshopt_optimizeVertexCache(localIndices.data(), localIndices.data(), srcIndexCount, uniqueVertices);
		meshopt_optimizeOverdraw(localIndices.data(), localIndices.data(), srcIndexCount, (const float*)tempPositions.data(), uniqueVertices, positionAttribute.stride, 1.05f);

		// simplify
		size_t optimizedIndexCount = srcIndexCount;
		if ( 0.0f < simplify && simplify < 1.0f ) {
			limen::stl::vector<Index> simplified(srcIndexCount);
			float targetError = FLT_MAX; // 1e-2f / simplify;
			float realError = 0.0f;

			optimizedIndexCount = meshopt_simplify(
				simplified.data(), localIndices.data(), srcIndexCount,
				(const float*)tempPositions.data(), uniqueVertices, positionAttribute.stride,
				srcIndexCount * simplify, targetError, meshopt_SimplifyLockBorder, &realError
			);

			//if ( verbose ) LIMEN_MSG_DEBUG("[View {}] Simplified: {} -> {}", viewIdx, srcIndexCount, optimizedIndexCount);
			localIndices.swap(simplified);
			localIndices.resize(optimizedIndexCount);
		}

		// optimize for vertex fetch
		limen::stl::vector<Index> fetchRemap(uniqueVertices);
		size_t finalVertices = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), localIndices.data(), optimizedIndexCount, uniqueVertices);
		meshopt_remapIndexBuffer(localIndices.data(), localIndices.data(), optimizedIndexCount, fetchRemap.data());

		// store to output buffer
		uint32_t outVertexOffset = outVertices[0].size() / mesh.vertex.attributes[0].stride;
		uint32_t outIndexOffset = outIndices.size();

		for ( size_t i = 0; i < localIndices.size(); ++i ) outIndices.emplace_back( localIndices[i] );

		// remap buffers
		for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
			auto& attr = mesh.vertex.attributes[a];
			const uint8_t* basePtr = (const uint8_t*) attr.pointer + srcVertexOffset * attr.stride;

			// double remap: source -> unique -> final
			limen::stl::vector<uint8_t> tempBuf(uniqueVertices * attr.stride);
			meshopt_remapVertexBuffer(tempBuf.data(), basePtr, srcVertexCount, attr.stride, remap.data());

			limen::stl::vector<uint8_t> finalBuf(finalVertices * attr.stride);
			meshopt_remapVertexBuffer(finalBuf.data(), tempBuf.data(), uniqueVertices, attr.stride, fetchRemap.data());

			outVertices[a].insert(outVertices[a].end(), finalBuf.begin(), finalBuf.end());
		}

		// update indirect buffer
		if ( drawCommands ) {
			drawCommands[cmdIdx].indexID = outIndexOffset;
			drawCommands[cmdIdx].indices = optimizedIndexCount;
			drawCommands[cmdIdx].vertexID = outVertexOffset;
			drawCommands[cmdIdx].vertices = finalVertices;
		}
	}

	// apply index buffer (if missing)
	if ( mesh.index.attributes.empty() ) {
		mesh.bindIndex<uint32_t>();
		mesh.bind(mesh);
	}

	// write indices to buffer
	mesh.index.count = outIndices.size();
	mesh.resizeIndices(mesh.index.count);
	uint8_t* dstIdx = mesh.getBuffer(mesh.index).data();
	for ( size_t i = 0; i < outIndices.size(); ++i ) writeIndex(dstIdx, i, mesh.index.size, outIndices[i]);

	// write vertices to buffer
	mesh.vertex.count = outVertices[0].size() / mesh.vertex.attributes[0].stride;
	for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
		auto& attr = mesh.vertex.attributes[a];
		mesh.buffers[attr.buffer].swap(outVertices[a]);
		attr.pointer = mesh.buffers[attr.buffer].data();
	}

	mesh.updateDescriptor();
	return true;
}

limen::stl::vector<float> ext::meshopt::computeLODs( size_t count, size_t maxLODs, size_t minIndices ) {
	limen::stl::vector<float> factors;
	factors.reserve(maxLODs);
	factors.emplace_back(1.0f);

	float factor = 1.0f;
	for (size_t i = 1; i < maxLODs; ++i) {
		factor *= 0.5f;
		if ( count * factor < minIndices ) break;
		factors.emplace_back(factor);
	}

	return factors;
}

// basically just optimize with a simplify factor anyways
bool ext::meshopt::simplify( limen::Mesh& mesh, float simplifyFactor ) {
	if ( simplifyFactor >= 1.0f || simplifyFactor <= 0.0f ) return false;

	mesh.updateDescriptor();
	const auto& views = mesh.buffer_views;
	if ( views.empty() ) return false;

	pod::DrawCommand* drawCommands = mesh.indirect.count > 0 ? (pod::DrawCommand*)mesh.getBuffer(mesh.indirect).data() : nullptr;
	const uint8_t* srcIndexData = mesh.index.count > 0 ? mesh.getBuffer(mesh.index).data() : nullptr;

	limen::stl::vector<uint32_t> outIndices;
	limen::stl::vector<limen::stl::vector<uint8_t>> outVertices(mesh.vertex.attributes.size());

	int posAttrIdx = -1;
	for ( size_t i = 0; i < mesh.vertex.attributes.size(); ++i ) {
		if ( mesh.vertex.attributes[i].descriptor.name == "position" ) {
			posAttrIdx = i; break;
		}
	}
	if ( posAttrIdx == -1 ) return false;

	for ( size_t viewIdx = 0; viewIdx < views.size(); ++viewIdx ) {
		auto& view = views[viewIdx];
		uint32_t cmdIdx = view.indirectIndex;

		uint32_t srcVertexOffset = view.vertex.first;
		uint32_t srcVertexCount  = view.vertex.count;
		uint32_t srcIndexOffset  = view.index.first;
		uint32_t srcIndexCount   = view.index.count;

		if ( srcIndexCount == 0 ) continue;

		limen::stl::vector<Index> localIndices(srcIndexCount);
		if ( srcIndexData ) {
			for ( size_t i = 0; i < srcIndexCount; ++i ) {
				localIndices[i] = readIndex(srcIndexData, srcIndexOffset + i, mesh.index.size);
			}
		} else {
			for ( size_t i = 0; i < srcIndexCount; ++i ) localIndices[i] = i;
		}

		auto& posAttr = mesh.vertex.attributes[posAttrIdx];
		const float* srcPositions = (const float*)((const uint8_t*)posAttr.pointer + srcVertexOffset * posAttr.stride);

		limen::stl::vector<Index> simplifiedIndices(srcIndexCount);
		float targetError = FLT_MAX;
		float realError = 0.0f;

		size_t optimizedIndexCount = meshopt_simplify(
			simplifiedIndices.data(), localIndices.data(), srcIndexCount,
			srcPositions, srcVertexCount, posAttr.stride,
			srcIndexCount * simplifyFactor, targetError, meshopt_SimplifyLockBorder, &realError
		);
		simplifiedIndices.resize(optimizedIndexCount);

		limen::stl::vector<Index> fetchRemap(srcVertexCount);
		size_t finalVertexCount = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), simplifiedIndices.data(), optimizedIndexCount, srcVertexCount);
		meshopt_remapIndexBuffer(simplifiedIndices.data(), simplifiedIndices.data(), optimizedIndexCount, fetchRemap.data());

		uint32_t newVertexOffset = outVertices[0].size() / mesh.vertex.attributes[0].stride;
		uint32_t newIndexOffset = outIndices.size();

		for ( uint32_t idx : simplifiedIndices ) {
			outIndices.emplace_back(idx);
		}

		for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
			auto& attr = mesh.vertex.attributes[a];
			const uint8_t* srcBase = (const uint8_t*)attr.pointer + srcVertexOffset * attr.stride;

			limen::stl::vector<uint8_t> remapped(finalVertexCount * attr.stride);
			meshopt_remapVertexBuffer(remapped.data(), srcBase, srcVertexCount, attr.stride, fetchRemap.data());

			outVertices[a].insert(outVertices[a].end(), remapped.begin(), remapped.end());
		}

		if ( drawCommands ) {
			drawCommands[cmdIdx].indexID  = newIndexOffset;
			drawCommands[cmdIdx].indices  = optimizedIndexCount;
			drawCommands[cmdIdx].vertexID = newVertexOffset;
			drawCommands[cmdIdx].vertices = finalVertexCount;
		}
	}

	mesh.index.count = outIndices.size();
	mesh.resizeIndices(mesh.index.count);
	uint8_t* dstIdx = mesh.getBuffer(mesh.index).data();
	for ( size_t i = 0; i < outIndices.size(); ++i ) writeIndex(dstIdx, i, mesh.index.size, outIndices[i]);

	mesh.vertex.count = outVertices[0].size() / mesh.vertex.attributes[0].stride;
	for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
		auto& attr = mesh.vertex.attributes[a];
		mesh.buffers[attr.buffer].swap(outVertices[a]);
		attr.pointer = mesh.buffers[attr.buffer].data();
	}

	mesh.updateDescriptor();
	return true;
}

limen::stl::vector<pod::LODMetadata> ext::meshopt::generateLODs( limen::Mesh& mesh, const limen::stl::vector<float>& lodFactors, bool indicesOnly ) { bool verbose = false;
	limen::stl::vector<pod::LODMetadata> lodMetadata;
	mesh.updateDescriptor();

	const auto& views = mesh.buffer_views;
	if ( views.empty() || lodFactors.empty() ) return lodMetadata;

	size_t numLODs = std::min(lodFactors.size(), (size_t)4);
	lodMetadata.resize(mesh.indirect.count);

	pod::DrawCommand* drawCommands = mesh.indirect.count > 0 ? (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data() : nullptr;
	if ( !drawCommands ) return lodMetadata;

	// store LOD0 as-is
	limen::stl::vector<uint32_t> outIndices(mesh.index.count);
	const uint8_t* srcIndexData = mesh.getBuffer(mesh.index).data();
	for ( size_t i = 0; i < mesh.index.count; ++i ) {
		outIndices[i] = readIndex(srcIndexData, i, mesh.index.size);
	}
	// write LOD0 data
	for ( size_t viewIdx = 0; viewIdx < views.size(); ++viewIdx ) {
		uint32_t cmdIdx = views[viewIdx].indirectIndex;
		auto& cmd = drawCommands[cmdIdx];
		lodMetadata[cmdIdx].levels[0].indices  = cmd.indices;
		lodMetadata[cmdIdx].levels[0].indexID  = cmd.indexID;
		lodMetadata[cmdIdx].levels[0].vertexID = cmd.vertexID;
		lodMetadata[cmdIdx].levels[0].vertices = cmd.vertices;
	}

	int posAttrIdx = -1;
	for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
		if ( mesh.vertex.attributes[a].descriptor.name == "position" ) {
			posAttrIdx = (int)a;
			break;
		}
	}
	if ( posAttrIdx == -1 ) return lodMetadata;

	limen::stl::vector<limen::stl::vector<uint8_t>> outVertices;
	if ( !indicesOnly ) {
		outVertices.resize(mesh.vertex.attributes.size());
		for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
			auto& attr = mesh.vertex.attributes[a];
			auto& buf = mesh.buffers[attr.buffer];
			outVertices[a].assign(buf.begin(), buf.end());
		}
	}

	// generate LOD1=>N
	for ( size_t lodIdx = 1; lodIdx < numLODs; ++lodIdx ) {
		float simplify = lodFactors[lodIdx];

		for ( size_t viewIdx = 0; viewIdx < views.size(); ++viewIdx ) {
			uint32_t cmdIdx = views[viewIdx].indirectIndex;

			// source from LOD0
			auto& cmd0 = lodMetadata[cmdIdx].levels[0];

			// copy default from LOD0
			lodMetadata[cmdIdx].levels[lodIdx] = lodMetadata[cmdIdx].levels[0];

			// generate LOD
			if ( 0.0f < simplify && simplify < 1.0f ) {
				float targetError = FLT_MAX;
				float realError = 0.0f;
				size_t currentIndicesCount = cmd0.indices;
				limen::stl::vector<Index> baseIndices(cmd0.indices);
				for ( size_t i = 0; i < cmd0.indices; ++i ) baseIndices[i] = outIndices[cmd0.indexID + i];

				limen::stl::vector<Index> lodIndices = baseIndices;

				const float* basePositions = nullptr;
				if ( !indicesOnly ) {
					basePositions = (const float*) (outVertices[posAttrIdx].data() + cmd0.vertexID * mesh.vertex.attributes[posAttrIdx].stride);
				} else {
					basePositions = (const float*) ((const uint8_t*)mesh.vertex.attributes[posAttrIdx].pointer + cmd0.vertexID * mesh.vertex.attributes[posAttrIdx].stride);
				}

				currentIndicesCount = meshopt_simplify(
					lodIndices.data(), baseIndices.data(), cmd0.indices,
					basePositions, cmd0.vertices, mesh.vertex.attributes[posAttrIdx].stride,
					cmd0.indices * simplify, targetError, meshopt_SimplifyLockBorder, &realError
				);

				// couldn't simplify further, use previous LOD
				size_t previousIndicesCount = lodMetadata[cmdIdx].levels[lodIdx - 1].indices;
				if ( currentIndicesCount == previousIndicesCount ) {
					lodMetadata[cmdIdx].levels[lodIdx] = lodMetadata[cmdIdx].levels[lodIdx - 1];
					continue;
				}

				lodIndices.resize(currentIndicesCount);

				if ( indicesOnly ) {
					meshopt_optimizeVertexCache(lodIndices.data(), lodIndices.data(), currentIndicesCount, cmd0.vertices);

					uint32_t lodIndexOffset = outIndices.size();

					lodMetadata[cmdIdx].levels[lodIdx].indices  = currentIndicesCount;
					lodMetadata[cmdIdx].levels[lodIdx].indexID  = lodIndexOffset;
					lodMetadata[cmdIdx].levels[lodIdx].vertexID = cmd0.vertexID;
					lodMetadata[cmdIdx].levels[lodIdx].vertices = cmd0.vertices;

					for ( size_t i = 0; i < currentIndicesCount; ++i ) outIndices.emplace_back(lodIndices[i]);

				} else {
					limen::stl::vector<Index> fetchRemap(cmd0.vertices);
					size_t uniqueVertices = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), lodIndices.data(), currentIndicesCount, cmd0.vertices);
					meshopt_remapIndexBuffer(lodIndices.data(), lodIndices.data(), currentIndicesCount, fetchRemap.data());

					uint32_t lodVertexOffset = outVertices[0].size() / mesh.vertex.attributes[0].stride;
					uint32_t lodIndexOffset = outIndices.size();

					lodMetadata[cmdIdx].levels[lodIdx].indices  = currentIndicesCount;
					lodMetadata[cmdIdx].levels[lodIdx].indexID  = lodIndexOffset;
					lodMetadata[cmdIdx].levels[lodIdx].vertexID = lodVertexOffset;
					lodMetadata[cmdIdx].levels[lodIdx].vertices = uniqueVertices;

					// append indices
					for ( size_t i = 0; i < currentIndicesCount; ++i ) outIndices.emplace_back(lodIndices[i]);
					// append vertices
					for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
						auto& attr = mesh.vertex.attributes[a];
						const uint8_t* srcPtr = outVertices[a].data() + cmd0.vertexID * attr.stride;

						limen::stl::vector<uint8_t> packed(uniqueVertices * attr.stride);
						meshopt_remapVertexBuffer(packed.data(), srcPtr, cmd0.vertices, attr.stride, fetchRemap.data());
						outVertices[a].insert(outVertices[a].end(), packed.begin(), packed.end());
					}
				}
			}
		}
	}

	// write indices to mesh
	mesh.index.count = outIndices.size();
	mesh.resizeIndices(mesh.index.count);
	uint8_t* dstIdx = mesh.getBuffer(mesh.index).data();
	for ( size_t i = 0; i < outIndices.size(); ++i ) writeIndex(dstIdx, i, mesh.index.size, outIndices[i]);

	if ( !indicesOnly ) {
		mesh.vertex.count = outVertices[0].size() / mesh.vertex.attributes[0].stride;
		for ( size_t a = 0; a < mesh.vertex.attributes.size(); ++a ) {
			auto& attr = mesh.vertex.attributes[a];
			mesh.buffers[attr.buffer].swap(outVertices[a]);
			attr.pointer = mesh.buffers[attr.buffer].data();
		}
	}

	mesh.updateDescriptor();
	return lodMetadata;
}
bool ext::meshopt::stripify( limen::Mesh& mesh ) {
	if ( mesh.topology == limen::mesh::Topology::STRIP ) return false;
	mesh.updateDescriptor();
	const auto& views = mesh.buffer_views;
	if ( views.empty() || mesh.index.count == 0 ) return false; // (a mesh without draw commands is one draw)

	const uint8_t* srcIndexData = mesh.getBuffer(mesh.index).data();
	const size_t size = mesh.index.size;
	const uint32_t restart = (uint32_t) limen::mesh::restartOf( size );

	// each draw's: its triangles in the order that makes the strips long, then strung together, every strip at an even place from where the draw's start
	// (one more end before one that would not be), so a triangle's place tells how it turns
	struct Range { uint32_t first = 0, count = 0; };
	limen::stl::vector<Range> ranges( views.size() );
	limen::stl::vector<uint32_t> outIndices;
	for ( size_t viewIdx = 0; viewIdx < views.size(); ++viewIdx ) {
		const auto& view = views[viewIdx];
		const size_t count = view.index.count - view.index.count % 3;
		ranges[viewIdx].first = (uint32_t) outIndices.size();
		if ( count == 0 ) continue;

		limen::stl::vector<Index> list( count ), ordered( count );
		uint32_t reached = 0;
		for ( size_t i = 0; i < count; ++i ) {
			list[i] = readIndex( srcIndexData, view.index.first + i, size );
			reached = std::max<uint32_t>( reached, list[i] + 1 );
		}
		if ( reached > restart ) return false; // (its last index would read as an end)
		meshopt_optimizeVertexCacheStrip( ordered.data(), list.data(), count, reached );
		limen::stl::vector<Index> strips( meshopt_stripifyBound( count ) );
		strips.resize( meshopt_stripify( strips.data(), ordered.data(), count, reached, ~0u ) );

		const size_t first = outIndices.size();
		for ( size_t start = 0; start < strips.size(); ) {
			size_t end = start;
			while ( end < strips.size() && strips[end] != ~0u ) ++end;
			if ( end > start ) {
				if ( outIndices.size() > first ) {
					outIndices.emplace_back( restart );
					if ( ( outIndices.size() - first ) & 1 ) outIndices.emplace_back( restart );
				}
				outIndices.insert( outIndices.end(), strips.begin() + start, strips.begin() + end );
			}
			start = end + 1;
		}
		ranges[viewIdx].count = (uint32_t) ( outIndices.size() - first );
	}

	pod::DrawCommand* drawCommands = mesh.indirect.count > 0 ? (pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data() : nullptr;
	for ( size_t viewIdx = 0; drawCommands && viewIdx < views.size(); ++viewIdx ) {
		if ( views[viewIdx].indirectIndex < 0 ) continue;
		auto& command = drawCommands[views[viewIdx].indirectIndex];
		command.indexID = ranges[viewIdx].first;
		command.indices = ranges[viewIdx].count;
	}
	mesh.index.count = outIndices.size();
	mesh.resizeIndices( mesh.index.count );
	uint8_t* dstIdx = mesh.getBuffer(mesh.index).data();
	for ( size_t i = 0; i < outIndices.size(); ++i ) writeIndex( dstIdx, i, size, outIndices[i] );
	mesh.topology = limen::mesh::Topology::STRIP;
	mesh.buffer_views.clear(); // (rebuilt: a mesh without draw commands would otherwise keep its one view as it was)
	mesh.updateDescriptor();
	return true;
}
#endif
