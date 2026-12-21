#pragma once

// an instance root's regions, see uf/engine/region/region.h: its model's `regions.list`, a region node owning its subtree; an importer
// declares them on a node as "region": { id, bounds: [[min], [max]] or anchor, portals: [{ to, at, radius }] }, "region_in": id
// for uf::graph::describe

#include <uf/config.h>
#include <uf/engine/region/region.h>
#include <uf/engine/graph/graph.h>

namespace uf {
	namespace region {
		struct UF_API RootRegions {
			Map map; // keyed by each region's declared `id`
			uf::stl::vector<int32_t> node;
			uf::stl::vector<uf::stl::vector<int32_t>> members;
			uf::stl::vector<Id> regionOf;
			uf::stl::vector<uf::stl::vector<int64_t>> chunks; // region keys per world chunk, `regions.chunks`
			size_t unresolved = 0;
			size_t oneSided = 0;
		};

		// reads an instance's regions from its root, replacing `out`; how many
		size_t UF_API fromRoot( uf::Object& root, RootRegions& out );
	}
}
