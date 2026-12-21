#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's mass (kg), surface (over its materials'), collider centre (its mass centre); read: a model was read into it
		struct UF_API ModelBody { float mass = 0; uf::stl::string surface; bool centered = false; pod::Vector3f center = {}; bool read = false; };
		// a model's meshes into a map's graph: of each body part the one `body` chooses, its materials skin family `skin`'s (mesh named mdlVariant);
		// its body into `model`
		bool UF_API loadMdl( uf::graph::ImportContext& graph, const uf::stl::string& filename, int32_t body = 0, int32_t skin = 0, ModelBody* model = NULL );
		// the name of a model's mesh of a body and skin (its file's for the first of both)
		uf::stl::string UF_API mdlVariant( const uf::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void UF_API readMdl( uf::graph::ImportContext& graph, const uf::stl::string& filename );
	}
}