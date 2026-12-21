#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		void UF_API loadBsp( uf::graph::ImportContext& import, const uf::stl::string& filename );
		// reparents the root's children under their parentname's node, keeping their world placement; `parentnames` by node, `targets` node by targetname
		// a cycle stays under the map at the node where it is found, else none of it would be reachable from the root
		void UF_API parentEntities( uf::graph::ImportContext& import, const uf::stl::unordered_map<int32_t, uf::stl::string>& parentnames, const uf::stl::unordered_map<uf::stl::string, size_t>& targets );
	}
}