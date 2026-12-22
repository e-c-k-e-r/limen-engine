#pragma once

// whether a mesh's data is in memory; evicted meshes are not drawn, showing their draws asks for the mesh
// world mesh levels come from setWorldDraws: 0 whole, 3 coarsest, -1 none; unset loads whole
// evicted: buffers cleared, graphics kept `graveyardFrames` frames since frames in flight use them
// graphs built by an importer have no cache to load from and are never evicted

#include <uf/engine/graph/graph.h>

namespace uf { namespace physics { class World; } }

namespace uf {
	namespace graph {
		enum MeshState : uint8_t { MESH_RESIDENT = 0, MESH_EVICTED = 1, MESH_LOADING = 2 };
		constexpr uint64_t graveyardFrames = 8;

		MeshState UF_API meshState( uf::Object& root, int32_t meshID );
		// whether a node's mesh is part of the static GI grid
		bool UF_API isStaticWorld( const uf::Object& root, const pod::Node& );
		// whether the mesh can be given up: reloadable, resident, unread, and every instance hidden
		// `why` gets the reason when not; `world` defaults to the current scene's
		bool UF_API canEvictMesh( uf::Object& root, int32_t meshID, uf::stl::string* why = NULL, const uf::physics::World* world = NULL );
		// frees a mesh's data and its graphics, false when it cannot
		bool UF_API evictMesh( uf::Object& root, int32_t meshID );
		// asks for an evicted mesh, true when it isn't resident
		bool UF_API requestMesh( uf::Object& root, int32_t meshID );
		size_t UF_API evictedBytes( uf::Object& root );
		// counts over the instance's holder
		size_t UF_API evictedMeshes( uf::Object& root );
		size_t UF_API loadingMeshes( uf::Object& root );

		// ids are places in the registry's `textures` once placed (uf::graph::place), a texture's `index` is the image slot
		struct TextureSlots {
			uf::stl::vector<uf::stl::string> flat, cube;
		};
		TextureSlots UF_API textureSlots( const uf::graph::Resources& );
		uf::stl::string UF_API imageOf( const uf::graph::Resources&, const TextureSlots& slots, int32_t texture, bool cube );

		size_t UF_API worldDrawCount( uf::Object& root );
		bool UF_API worldDrawBoxes( uf::Object& root, uf::stl::vector<pod::Vector3f>& lo, uf::stl::vector<pod::Vector3f>& hi, uf::stl::vector<uint32_t>* chunks = NULL ); // chunks: each draw's auxID
		// the levels of the draws that are to be in memory, true when it differs from before
		bool UF_API setWorldDraws( uf::Object& root, const uf::stl::vector<int8_t>& levels );
		// whether the requested levels, if any, are in memory; `reload` applies them
		bool UF_API worldDrawsApplied( uf::Object& root );
		// draws whose draw command is not empty
		size_t UF_API worldDrawsResident( uf::Object& root );
	}
}
