#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace limen {
	namespace procgen {
		// a graph of boxes, ramps, stairs, planes and spheres declared in JSON, *.shapes: see shapes.cpp
		void LIMEN_API loadShapes( limen::graph::ImportContext& import, const limen::stl::string& filename );
	}
}
