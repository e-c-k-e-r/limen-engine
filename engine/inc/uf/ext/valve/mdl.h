#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's mass in kg, its surface over its materials', its collider's mass centre; `read`: a model was read into it
		struct UF_API ModelBody { float mass = 0; uf::stl::string surface; bool centered = false; pod::Vector3f center = {}; bool read = false; };
		// a model's meshes into a map's import: per body part the one `body` picks, materials from skin family `skin`, the mesh named by mdlVariant
		bool UF_API loadMdl( uf::graph::ImportContext& import, const uf::stl::string& filename, int32_t body = 0, int32_t skin = 0, ModelBody* modelBody = NULL );
		// a model's mesh name for a body and skin: the filename for 0 and 0
		uf::stl::string UF_API mdlVariant( const uf::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void UF_API readMdl( uf::graph::ImportContext& import, const uf::stl::string& filename );
	}
}