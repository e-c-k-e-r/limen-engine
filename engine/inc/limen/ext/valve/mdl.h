#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's mass in kg, its surface over its materials', its collider's mass centre; `read`: a model was read into it
		struct LIMEN_API ModelBody { float mass = 0; limen::stl::string surface; bool centered = false; pod::Vector3f center = {}; bool read = false; };
		// a model's meshes into a map's import: per body part the one `body` picks, materials from skin family `skin`, the mesh named by mdlVariant
		bool LIMEN_API loadMdl( limen::graph::ImportContext& import, const limen::stl::string& filename, int32_t body = 0, int32_t skin = 0, ModelBody* modelBody = NULL );
		// a model's mesh name for a body and skin: the filename for 0 and 0
		limen::stl::string LIMEN_API mdlVariant( const limen::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void LIMEN_API readMdl( limen::graph::ImportContext& import, const limen::stl::string& filename );
	}
}