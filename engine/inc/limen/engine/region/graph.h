#pragma once

// an instance root's regions, see limen/engine/region/region.h: its model's `regions.list`, a region node owning its subtree; an importer
// declares them on a node as "region": { id, bounds: [[min], [max]] or anchor, portals: [{ to, at, radius }] }, "region_in": id
// for limen::graph::describe

#include <limen/config.h>
#include <limen/engine/region/region.h>
#include <limen/engine/graph/graph.h>

namespace limen {
	namespace region {
		struct LIMEN_API RootRegions {
			Map map; // keyed by each region's declared `id`
			limen::stl::vector<int32_t> node;
			limen::stl::vector<limen::stl::vector<int32_t>> members;
			limen::stl::vector<Id> regionOf;
			limen::stl::vector<limen::stl::vector<int64_t>> chunks; // region keys per world chunk, `regions.chunks`
			size_t unresolved = 0;
			size_t oneSided = 0;
		};

		// reads an instance's regions from its root, replacing `out`; how many
		size_t LIMEN_API fromRoot( limen::Object& root, RootRegions& out );
	}
}
