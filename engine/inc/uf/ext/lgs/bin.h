#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		struct UF_API Skeleton {
			uf::stl::vector<int32_t> ids;
			uf::stl::vector<int32_t> parents;
			uf::stl::vector<pod::Vector3f> positions; // in the game's space and units
			// 1 for a joint; a stretchy joint (knee, elbow) has two more knots turning by a third and two thirds, a two bone blend is off by up to 5 cm
			uf::stl::vector<float> fractions;
			inline bool empty() const { return ids.empty(); }
		};

		// `skeleton`, if given, is filled for a model that has one
		bool UF_API loadBin( uf::graph::ImportContext& graph, const uf::stl::string& filename, Skeleton* skeleton = NULL );
	}
}
#endif