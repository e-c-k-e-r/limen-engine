#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		struct LIMEN_API Skeleton {
			limen::stl::vector<int32_t> ids;
			limen::stl::vector<int32_t> parents;
			limen::stl::vector<pod::Vector3f> positions; // in the game's space and units
			// 1 for a joint; a stretchy joint, knee or elbow, adds two knots turning by a third and two thirds; a two-bone blend is off by up to 5 cm
			limen::stl::vector<float> fractions;
			inline bool empty() const { return ids.empty(); }
		};

		// `skeleton`, if given, is filled for a model that has one
		bool LIMEN_API loadBin( limen::graph::ImportContext& import, const limen::stl::string& filename, Skeleton* skeleton = NULL );
	}
}
#endif