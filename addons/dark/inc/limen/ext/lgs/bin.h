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
			// a rigid model's joints (Look::jointed): its sub-objects' names, the JointPos each moves by (-1 none), how (0 not, 1 turns, 2 slides)
			limen::stl::vector<limen::stl::string> names;
			limen::stl::vector<int32_t> parms;
			limen::stl::vector<uint8_t> movements;
			// its vhots (places: a gun's muzzle) as the model is at rest, the game's axes and units, and the joint each is on
			struct Place { uint32_t id = 0; pod::Vector3f position = {}; int32_t joint = -1; };
			limen::stl::vector<Place> places;
			inline bool empty() const { return ids.empty(); }
		};

		// an object's look over its model's (RenderAlpha, SelfIllum, RenderType unlit): a model shown so has a mesh and materials of its own
		struct Look {
			float alpha = 1.0f;
			std::optional<float> illumination; // a rigid model's illuminated materials' scale, else glow added to all of a creature's
			bool unlit = false;
			bool jointed = false; // a rigid model's sub-objects are joints of a skinned mesh (a camera's head, a turret's top and gun: they turn and slide)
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