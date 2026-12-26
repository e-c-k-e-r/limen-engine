#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>

#include <optional>

namespace ext {
	namespace lgs {
		struct Skeleton {
			limen::stl::vector<int32_t> ids;
			limen::stl::vector<int32_t> parents;
			limen::stl::vector<pod::Vector3f> positions; // in the game's space and units
			// 1 for a joint; a stretchy joint, knee or elbow, adds two knots turning by a third and two thirds; a two-bone blend is off by up to 5 cm
			limen::stl::vector<float> fractions;
			inline bool empty() const { return ids.empty(); }
		};

		// an object's look over its model's (RenderAlpha, SelfIllum, RenderType unlit): a model shown so has a mesh and materials of its own
		struct Look {
			float alpha = 1.0f;
			std::optional<float> illumination; // a rigid model's illuminated materials' scale, else glow added to all of a creature's
			bool unlit = false;
			// what its mesh's name has after the file's: none for the model's own look
			limen::stl::string suffix() const;
		};

		// `skeleton`, if given, is filled for a model that has one
		// `facing`, if given: the way its faces look, summed (a flat decal's own outward normal; a closed model's near none), the engine's axes
		bool loadBin( limen::graph::ImportContext& import, const limen::stl::string& filename, Skeleton* skeleton = NULL, const Look& look = {}, pod::Vector3f* facing = NULL );
		// a rigid model's vhots (its places: a gun's muzzle, its shells' port) by id, its materials' names, its box; the engine's axes and metres
		struct BinInfo { limen::stl::vector<std::pair<uint32_t, pod::Vector3f>> vhots; limen::stl::vector<limen::stl::string> materials; pod::Vector3f min = {}, max = {}; };
		bool binInfo( const limen::stl::string& filename, BinInfo& out );
	}
}
#endif