#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/procgen/town.h>

namespace limen {
	namespace procgen {
		// the town's plan as flat-coloured shapes under the map's world node, cut into chunks of plots
		void LIMEN_API loadTown( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// the same, from the plan
		void LIMEN_API makeTown( limen::graph::ImportContext& import, const Town& town, float cell, float relief = 0.0f );
	}
}
