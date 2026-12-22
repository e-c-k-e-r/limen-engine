#pragma once

// whether what a node draws is drawn: hidden only leaves its instances out of the draws
// everything else stays so showing it again loses nothing; copies of the resources start with all shown

#include <limen/engine/graph/graph.h>

namespace limen {
	namespace graph {
		// hides or shows a node's draws, true when that changed something
		bool LIMEN_API setHidden( limen::Object& root, const pod::Node& node, bool hidden = true );
		// hidden objects in the graphs' renderer scene
		size_t LIMEN_API hiddenCount( const limen::graph::Drawn& );
	}
}
