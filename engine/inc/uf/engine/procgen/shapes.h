#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace uf {
	namespace procgen {
		// a graph of boxes, ramps, stairs, planes and spheres declared in JSON, *.shapes: see shapes.cpp
		void UF_API loadShapes( uf::graph::ImportContext& import, const uf::stl::string& filename );
	}
}
