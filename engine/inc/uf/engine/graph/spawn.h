#pragma once

// a node and below taken out of the scene and put back, for regions that are not resident

#include <uf/engine/graph/graph.h>

namespace uf {
	namespace graph {
		// (what is out is its instance's: uf::graph::Instance)
		size_t UF_API despawn( uf::Object& root, int32_t index );
		size_t UF_API spawn( uf::Object& root, int32_t index );
		bool UF_API despawned( const uf::Object& root, int32_t index ); // (and not spawned since)
		bool UF_API gone( const uf::Object& root, int32_t index );
	}
}
