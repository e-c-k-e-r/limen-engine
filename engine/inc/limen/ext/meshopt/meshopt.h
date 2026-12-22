#pragma once

#include <limen/config.h>
#include <limen/utils/mesh/mesh.h>

#if LIMEN_USE_MESHOPT
#include <meshoptimizer.h>
#endif

namespace ext {
	namespace meshopt {
		bool LIMEN_API optimize( limen::Mesh&, float simplify = 1.0f, size_t = SIZE_MAX, bool verbose = false );
		bool LIMEN_API simplify( limen::Mesh&, float simplify = 1.0f );
		// each draw's triangles as strips (limen::mesh::Topology::STRIP): false, and the mesh as it was, when it is strips already or an index would read as a strip's end
		bool LIMEN_API stripify( limen::Mesh& );

		limen::stl::vector<float> computeLODs( size_t count, size_t maxLODs = 4, size_t minIndices = 3 );
		limen::stl::vector<pod::LODMetadata> LIMEN_API generateLODs( limen::Mesh&, const limen::stl::vector<float>&, bool verbose = false );

		template<typename T, typename U = uint32_t>
		bool optimize( limen::Meshlet_T<T,U>& meshlet, float simplify = 1.0f, size_t o = SIZE_MAX, bool verbose = false ) {
		#if LIMEN_USE_MESHOPT
			size_t indicesCount = meshlet.indices.size();
			limen::stl::vector<U> remap(indicesCount);

			size_t verticesCount = meshopt_generateVertexRemap(&remap[0], &meshlet.indices[0], indicesCount, &meshlet.vertices[0], meshlet.vertices.size(), sizeof(T));
			limen::stl::vector<T> vertices(verticesCount);
			limen::stl::vector<U> indices(indicesCount);

			meshopt_remapIndexBuffer(&indices[0], &meshlet.indices[0], indicesCount, &remap[0]);
			meshopt_remapVertexBuffer(&vertices[0], &meshlet.vertices[0], meshlet.vertices.size(), sizeof(T), &remap[0]);

			//
			meshopt_optimizeVertexCache(&indices[0], &indices[0], indicesCount, verticesCount);
			//
			meshopt_optimizeOverdraw(&indices[0], &indices[0], indicesCount, &vertices[0].position.x, verticesCount, sizeof(T), 1.05f);
			//
			meshopt_optimizeVertexFetch(&vertices[0], &indices[0], indicesCount, &vertices[0], verticesCount, sizeof(T));
			
			// almost always causes ID discontinuities
			if ( 0.0f < simplify && simplify < 1.0f ) {
				limen::stl::vector<U> indicesSimplified(indicesCount);

				size_t targetIndices = indicesCount * simplify;
				float targetError = 1e-2f / simplify;

				float realError = 0.0f;
				size_t realIndices = meshopt_simplify(&indicesSimplified[0], &indices[0], indicesCount, &meshlet.vertices[0].position.x, verticesCount, sizeof(T), indicesCount * simplify, targetError, 0, &realError);
			//	size_t realIndices = meshopt_simplifySloppy(&indicesSimplified[0], &indices[0], indicesCount, &meshlet.vertices[0].position.x, verticesCount, sizeof(T), targetIndices);
				
				if ( verbose ) LIMEN_MSG_DEBUG_IN(Asset, "[Simplified] indices: {} -> {} | error: {} -> {}", indicesCount, realIndices, targetError, realError);

				indicesCount = realIndices;
				indices.swap( indicesSimplified );
			}

			meshlet.primitive.drawCommand.indices = indicesCount;
			meshlet.primitive.drawCommand.vertices = verticesCount;
		#endif
			return true;
		}
	}
}