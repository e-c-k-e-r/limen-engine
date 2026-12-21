#pragma once

// a node and below taken out of the scene and put back, for regions that are not resident; what is out is tracked on the uf::graph::Instance

#include <uf/engine/graph/graph.h>

namespace uf {
	namespace graph {
		// destroys the node's entities and those below, or with `detached` takes them out alive: not ticked, drawn, collided nor found
		// detached topmost entities go in `detached` and are the caller's to free; returns how many nodes had entities
		size_t UF_API despawn( uf::Object& root, int32_t index, uf::stl::vector<uf::Object*>* detached = NULL );
		// puts a despawned node back under its parent's entity: a detached entity as it was and woken, a destroyed one recreated
		// returns how many are in the scene again
		size_t UF_API spawn( uf::Object& root, int32_t index );
		// makes a node with no entity (never made: its delta left it out, or its region was away as it loaded) as spawn() makes a despawned one
		size_t UF_API spawnUnmade( uf::Object& root, int32_t index );
		bool UF_API despawned( const uf::Object& root, int32_t index ); // and not spawned since
		bool UF_API gone( const uf::Object& root, int32_t index );
	}
}
