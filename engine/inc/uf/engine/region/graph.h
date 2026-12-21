#pragma once

// regions of a graph (see uf/engine/region/region.h): those it lists (its `regions.list`), a node that is one with everything below it; as an
// importer says them of a node: "region": { id, bounds: [[min], [max]] or anchor, portals: [{ to, at, radius }] }, "region_in": id (uf::graph::describe)

#include <uf/config.h>
#include <uf/engine/region/region.h>
#include <uf/engine/graph/graph.h>

namespace uf {
	namespace region {
		struct UF_API GraphRegions {
			Map map; // the key of a region is the `id` it said
			uf::stl::vector<int32_t> node;
			uf::stl::vector<uf::stl::vector<int32_t>> members;
			uf::stl::vector<Id> regionOf;
			uf::stl::vector<uf::stl::vector<int64_t>> chunks; // region keys per world chunk (`regions.chunks`)
			size_t unresolved = 0;
			size_t oneSided = 0;
		};

		// Reads the regions of an instance (on its root), replacing what `out` had. How many
		size_t UF_API fromGraph( uf::Object& root, GraphRegions& out );
	}
}
