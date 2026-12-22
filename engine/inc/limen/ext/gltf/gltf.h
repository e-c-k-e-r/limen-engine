#pragma once

#include <limen/config.h>

#if LIMEN_USE_GLTF

#include <limen/engine/graph/graph.h>
#include <limen/engine/object/object.h>

namespace ext {
	namespace gltf {		
		void LIMEN_API load( limen::graph::ImportContext&, const limen::stl::string& );
	}
}
#endif