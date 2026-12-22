#pragma once

// whether a mesh's data is in memory; evicted meshes are not drawn, showing their draws asks for the mesh
// world mesh levels come from setWorldDraws: 0 whole, 3 coarsest, -1 none; unset loads whole
// evicted: buffers cleared, graphics kept `graveyardFrames` frames since frames in flight use them
// graphs built by an importer have no cache to load from and are never evicted

#include <limen/engine/graph/graph.h>

namespace limen { namespace physics { class World; } }

namespace limen {
	namespace graph {
		enum MeshState : uint8_t { MESH_RESIDENT = 0, MESH_EVICTED = 1, MESH_LOADING = 2 };
		constexpr uint64_t graveyardFrames = 8;

		MeshState LIMEN_API meshState( limen::Object& root, int32_t meshID );
		// whether a node's mesh is part of the static GI grid
		bool LIMEN_API isStaticWorld( const limen::Object& root, const pod::Node& );
		// whether the mesh can be given up: reloadable, resident, unread, and every instance hidden
		// `why` gets the reason when not; `world` defaults to the current scene's
		bool LIMEN_API canEvictMesh( limen::Object& root, int32_t meshID, limen::stl::string* why = NULL, const limen::physics::World* world = NULL );
		// frees a mesh's data and its graphics, false when it cannot
		bool LIMEN_API evictMesh( limen::Object& root, int32_t meshID );
		// asks for an evicted mesh, true when it isn't resident
		bool LIMEN_API requestMesh( limen::Object& root, int32_t meshID );
		size_t LIMEN_API evictedBytes( limen::Object& root );
		// counts over the instance's holder
		size_t LIMEN_API evictedMeshes( limen::Object& root );
		size_t LIMEN_API loadingMeshes( limen::Object& root );

		// ids are places in the registry's `textures` once placed (limen::graph::place), a texture's `index` is the image slot
		struct TextureSlots {
			limen::stl::vector<limen::stl::string> flat, cube;
		};
		TextureSlots LIMEN_API textureSlots( const limen::graph::Resources& );
		limen::stl::string LIMEN_API imageOf( const limen::graph::Resources&, const TextureSlots& slots, int32_t texture, bool cube );

		size_t LIMEN_API worldDrawCount( limen::Object& root );
		bool LIMEN_API worldDrawBoxes( limen::Object& root, limen::stl::vector<pod::Vector3f>& lo, limen::stl::vector<pod::Vector3f>& hi, limen::stl::vector<uint32_t>* chunks = NULL ); // chunks: each draw's auxID
		// the levels of the draws that are to be in memory, true when it differs from before
		bool LIMEN_API setWorldDraws( limen::Object& root, const limen::stl::vector<int8_t>& levels );
		// whether the requested levels, if any, are in memory; `reload` applies them
		bool LIMEN_API worldDrawsApplied( limen::Object& root );
		// draws whose draw command is not empty
		size_t LIMEN_API worldDrawsResident( limen::Object& root );
	}
}
