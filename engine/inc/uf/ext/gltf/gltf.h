#pragma once

#include <uf/config.h>

#if UF_USE_GLTF

#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>

namespace ext {
	namespace gltf {		
		void UF_API load( uf::graph::ImportContext&, const uf::stl::string& );
		void UF_API save( const uf::stl::string&, const uf::graph::ImportContext& );
	}
}
#endif