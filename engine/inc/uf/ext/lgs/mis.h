#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace lgs {
		void UF_API loadMis( pod::Graph& graph, const uf::stl::string& filename );
		// a Dark object as the engine's classes (a RotDoor's or TransDoor's Mover, a button script's Button, the default frob's), written into its node
		// from what its importer read of it (`dark`): its ID, its links and those to it, and the relations its signals go along too. False: nothing more was
		// written (it had them, or is none)
		bool UF_API describeClass( pod::Graph& graph, pod::Node& node );
	}
}
#endif