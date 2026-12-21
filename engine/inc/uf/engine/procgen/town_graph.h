#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/procgen/town.h>

namespace uf {
	namespace procgen {
		// the town's plan as flat-coloured shapes under the map's world node, cut into chunks of plots
		void UF_API loadTown( uf::graph::ImportContext& import, const uf::stl::string& filename );
		// the same, from the plan
		void UF_API makeTown( uf::graph::ImportContext& import, const Town& town, float cell, float relief = 0.0f );
	}
}
