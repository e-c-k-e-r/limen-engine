#pragma once

#include <uf/utils/mesh/mesh.h>

// skinning on the CPU, for a renderer with no shader for it (GL's fixed function, the PVR): an instance's positions, the sum of its weighted joints
// (graph/base/skinned.vert), in its object's space (its model matrix does the rest)
namespace uf {
	namespace mesh {
		struct UF_API Skin {
			// what is read, built once for the mesh: its positions (and normals, when they are asked for) as floats, and each draw's vertices by joint with
			// their weights (a joint's matrix loaded once over its own)
			const uint8_t* source = NULL; // (the mesh's positions it was built from)
			size_t count = 0;
			uf::stl::vector<pod::Vector3f> positions, normals;
			struct Draw {
				uf::stl::vector<uint32_t> joints, offsets; // joints[k]'s vertices and weights: [ offsets[k], offsets[k + 1] )
				uf::stl::vector<uint32_t> vertices, unweighted; // (unweighted: where it is, no joint moves it)
				uf::stl::vector<float> weights;
			};
			uf::stl::vector<Draw> draws;

			// rebuilt when the positions are another mesh's (or its vertex or draw count changed, or normals are asked for that were not): true when it was
			bool prepare( const uf::Mesh::Attribute& position, const uf::Mesh::Attribute& joints, const uf::Mesh::Attribute& weights, const pod::DrawCommand* commands, size_t drawCount, size_t vertexCount, const uf::Mesh::Attribute* normal = NULL );
			// draw `d` of an instance whose joints start at `base`: its vertices' positions written into `out` (as many as the mesh has vertices), and its
			// normals into `normalsOut` when it is given and normals were read (turned by the joints, not of unit length)
			void apply( size_t d, const pod::DrawCommand& command, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f* out, size_t outCount, pod::Vector3f* normalsOut = NULL ) const;
		};
	}
}
