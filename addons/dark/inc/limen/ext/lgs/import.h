#pragma once

#include <limen/config.h>
#include <limen/engine/property/property.h>

namespace ext {
	namespace lgs {
		// a Dark import's own settings, `graph.dark.*` (limen/engine/graph/importer.h): creatures stand in their idle pose
		struct LIMEN_API Import {
			bool idle = true;
			static const limen::property::Table& properties();
		};
	}
}
