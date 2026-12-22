#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace valve {
		void LIMEN_API loadBsp( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// reparents the root's children under their parentname's node, keeping their world placement; `parentnames` by node, `targets` node by targetname
		// a cycle stays under the map at the node where it is found, else none of it would be reachable from the root
		void LIMEN_API parentEntities( limen::graph::ImportContext& import, const limen::stl::unordered_map<int32_t, limen::stl::string>& parentnames, const limen::stl::unordered_map<limen::stl::string, size_t>& targets );
	}
}