#pragma once

#include <limen/utils/mesh/mesh.h>

// skinning on the CPU, for a renderer with no shader for it (GL's fixed function, the PVR): an instance's positions, the sum of its weighted joints
// (graph/base/skinned.vert), in its object's space (its model matrix does the rest)
namespace limen {
	namespace mesh {
		struct LIMEN_API Skin {
			// what is read, built once for the mesh: its positions (and normals, when they are asked for) as floats, and each draw's vertices' joints and
			// weights in the vertices' order (skinned vertex by vertex: what is read and written walked once, in order)
			const uint8_t* source = NULL; // (the mesh's positions it was built from)
			size_t count = 0;
			limen::stl::vector<pod::Vector3f> positions, normals;
			struct Draw {
				struct Influence { float weight; uint32_t joint; }; // (the joint from the instance's first)
				size_t first = 0; // its first vertex
				limen::stl::vector<uint8_t> counts; // each vertex's joints (none: it is where it is)
				limen::stl::vector<Influence> influences; // each vertex's, in its joints' order, one vertex's after another's
				uint32_t top = 0; // one past the last joint read
				// the joints its vertices are moved by, in order, and joints[k]'s vertices' box where they are (boxes[2k], boxes[2k + 1]: its least and most), the
				// unweighted's last; `boxed`: each vertex's weights are none below zero and sum to one, so a vertex skinned is among its joints' boxes moved
				limen::stl::vector<uint32_t> joints;
				limen::stl::vector<pod::Vector3f> boxes;
				bool boxed = false;
			};
			limen::stl::vector<Draw> draws;

			// rebuilt when the positions are another mesh's (or its vertex or draw count changed, or normals are asked for that were not): true when it was
			bool prepare( const limen::Mesh::Attribute& position, const limen::Mesh::Attribute& joints, const limen::Mesh::Attribute& weights, const pod::DrawCommand* commands, size_t drawCount, size_t vertexCount, const limen::Mesh::Attribute* normal = NULL );
			// draw `d` of an instance whose joints start at `base`: its vertices' positions written into `out` (as many as the mesh has vertices), and its
			// normals into `normalsOut` when it is given and normals were read (turned by the joints, not of unit length); a vertex is the sum of its joints'
			// matrices over it, each weighted, in its joints' order (a joint past `jointCount` moves nothing)
			void apply( size_t d, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f* out, size_t outCount, pod::Vector3f* normalsOut = NULL ) const;
			// the box draw `d`'s vertices are in once apply has skinned them so (in its object's space, without skinning them): each joint's box moved by it;
			// false when it cannot say (weights that do not sum to one, a joint past `jointCount`)
			bool bounds( size_t d, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f& min, pod::Vector3f& max ) const;
		};
	}
}
