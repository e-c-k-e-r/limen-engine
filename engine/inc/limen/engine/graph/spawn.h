#pragma once

// a node and below taken out of the scene and put back, for regions that are not resident; what is out is tracked on the limen::graph::Instance

#include <limen/engine/graph/graph.h>

namespace limen {
	namespace graph {
		// destroys the node's entities and those below, or with `detached` takes them out alive: not ticked, drawn, collided nor found
		// detached topmost entities go in `detached` and are the caller's to free; returns how many nodes had entities
		size_t LIMEN_API despawn( limen::Object& root, int32_t index, limen::stl::vector<limen::Object*>* detached = NULL );
		// puts a despawned node back under its parent's entity: a detached entity as it was and woken, a destroyed one recreated
		// returns how many are in the scene again
		size_t LIMEN_API spawn( limen::Object& root, int32_t index );
		// makes a node with no entity (never made: its delta left it out, or its region was away as it loaded) as spawn() makes a despawned one
		size_t LIMEN_API spawnUnmade( limen::Object& root, int32_t index );
		bool LIMEN_API despawned( const limen::Object& root, int32_t index ); // and not spawned since
		bool LIMEN_API gone( const limen::Object& root, int32_t index );
	}
}
