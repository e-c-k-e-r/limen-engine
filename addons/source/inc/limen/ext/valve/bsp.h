#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace valve {
		void loadBsp( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// reparents the root's children under their parentname's node, keeping their world placement; `parentnames` by node, `targets` node by targetname
		// a cycle stays under the map at the node where it is found, else none of it would be reachable from the root
		// `placed`: where the map put a parent that starts elsewhere (a door that starts open), by node: what is under it is placed about that, so it
		// starts where the parent does, as Source parents before it spawns
		void parentEntities( limen::graph::ImportContext& import, const limen::stl::unordered_map<int32_t, limen::stl::string>& parentnames, const limen::stl::unordered_map<limen::stl::string, size_t>& targets,
			const limen::stl::unordered_map<int32_t, pod::Transform<>>& placed = {} );
	}
}