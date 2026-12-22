#pragma once

#include <limen/engine/graph/graph.h>

#if LIMEN_USE_XATLAS
namespace ext {
	namespace xatlas {
		size_t LIMEN_API unwrap( limen::graph::ImportContext& );
	}
}
#endif