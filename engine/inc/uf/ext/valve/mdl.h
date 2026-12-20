#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's meshes into a map's graph: of each body part the one `body` chooses, its materials skin family `skin`'s (mesh named mdlVariant)
		bool UF_API loadMdl( pod::Graph& graph, const uf::stl::string& filename, int32_t body = 0, int32_t skin = 0 );
		// the name of a model's mesh of a body and skin (its file's for the first of both)
		uf::stl::string UF_API mdlVariant( const uf::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void UF_API readMdl( pod::Graph& graph, const uf::stl::string& filename );
	}
}