#pragma once

// whether a mesh's data is in memory; evicted meshes are not drawn, showing their draws asks for the mesh
// world mesh levels come from setWorldDraws: 0 whole, 3 coarsest, -1 none; unset loads whole
// evicted: buffers cleared, graphics kept `graveyardFrames` frames since frames in flight use them
// importer-made graphs have no cache to load from and are never evicted

#include <uf/engine/graph/graph.h>

namespace pod { struct World; }

namespace uf {
	namespace graph {
		enum MeshState : uint8_t { MESH_RESIDENT = 0, MESH_EVICTED = 1, MESH_LOADING = 2 };
		constexpr uint64_t graveyardFrames = 8;

		MeshState UF_API meshState( pod::Graph& graph, int32_t meshID );
		// whether a node's mesh is part of the static GI grid
		bool UF_API isStaticWorld( const pod::Graph&, const pod::Node& );
		// whether the mesh can be given up: reloadable, resident, unread, and every instance hidden
		// `why` says what it is when not; `world` defaults to the current scene's
		bool UF_API canEvictMesh( pod::Graph& graph, int32_t meshID, uf::stl::string* why = NULL, const pod::World* world = NULL );
		// Gives up the data of a mesh and the graphics that drew it. False when it cannot be
		bool UF_API evictMesh( pod::Graph& graph, int32_t meshID );
		// asks for an evicted mesh, true when it isn't resident
		bool UF_API requestMesh( pod::Graph& graph, int32_t meshID );
		size_t UF_API evictedBytes( pod::Graph& graph );
		// How many meshes of where the graph is (uf::graph::ofGraph) are evicted or loading
		size_t UF_API evictedMeshes( pod::Graph& graph );
		size_t UF_API loadingMeshes( pod::Graph& graph );

		// ids are places in the registry's `textures` after `process`, a texture's `index` is the image slot
		struct TextureSlots {
			uf::stl::vector<uf::stl::string> flat, cube;
		};
		TextureSlots UF_API textureSlots( const uf::graph::Resources& );
		uf::stl::string UF_API imageOf( const uf::graph::Resources&, const TextureSlots& slots, int32_t texture, bool cube );

		size_t UF_API worldDrawCount( pod::Graph& graph );
		bool UF_API worldDrawBoxes( pod::Graph& graph, uf::stl::vector<pod::Vector3f>& lo, uf::stl::vector<pod::Vector3f>& hi, uf::stl::vector<uint32_t>* chunks = NULL ); // (and each draw's chunk, its auxID: what an importer cut the world into)
		// the levels of the draws that are to be in memory, true when it differs from before
		bool UF_API setWorldDraws( pod::Graph& graph, const uf::stl::vector<int8_t>& levels );
		// Whether what was said is what is in memory (or nothing was said): `reload` is what makes it so
		bool UF_API worldDrawsApplied( pod::Graph& graph );
		// How many draws are in memory (their draw command is not empty)
		size_t UF_API worldDrawsResident( pod::Graph& graph );
	}
}
