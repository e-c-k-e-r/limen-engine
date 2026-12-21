#pragma once

// whether what a node draws is drawn: hidden only leaves its instances out of the draws
// everything else stays so showing it again loses nothing; copies of the storage start with all shown

#include <uf/engine/graph/graph.h>

namespace uf {
	namespace graph {
		// hides or shows a node's draws, true when that changed something
		bool UF_API setHidden( pod::Graph& graph, const pod::Node& node, bool hidden = true );
		bool UF_API isHidden( pod::Graph& graph, const pod::Node& node );
		// How many objects of a renderer scene of graphs are hidden
		size_t UF_API hiddenCount( const uf::graph::Drawn& );
	}
}
