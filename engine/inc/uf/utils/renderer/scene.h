#pragma once

// the indirection the shaders read through, laid out by the renderer per scene: objects (OBJECTS), their rows (INSTANCES, one per draw of
// their mesh), joints (JOINTS), each mesh's draw commands. the engine names objects by ObjectId and never sees a place
#include <uf/utils/renderer/backend.h>
#include <uf/utils/renderer/material.h>
#include <uf/utils/mesh/mesh.h>

namespace uf {
	namespace renderer {
		typedef uint32_t ObjectId;

		// a mesh's draws in a scene: copied (the engine keeps its own, streaming reads it), given again when they change
		void UF_API setDraws( SceneId, MeshId, const uf::stl::vector<pod::Primitive>& draws );
		// drawn in the scene: its graphic made while it has objects (the first state given)
		void UF_API drawMesh( SceneId, MeshId, const DrawState& );
		// not drawn, every scene's; its objects keep their rows
		void UF_API undrawMesh( MeshId );
		bool UF_API meshDrawn( SceneId, MeshId );

		// a slot in OBJECTS, a row per draw, `joints` matrices; still: not what moves for the GI
		ObjectId UF_API addObject( SceneId, MeshId, uint32_t joints = 0, bool still = false );
		void UF_API removeObject( ObjectId );
		void UF_API setObject( ObjectId, const pod::Instance::Object& );
		void UF_API setJoints( ObjectId, const pod::Matrix4f* joints, size_t count );
		void UF_API setHidden( ObjectId, bool );
		bool UF_API isHidden( ObjectId );
		size_t UF_API hiddenObjects( SceneId );

		void UF_API setMaterials( SceneId, const uf::stl::vector<pod::Material>& );
		void UF_API setTextures( SceneId, const uf::stl::vector<pod::Texture>& );

		// lays out and uploads what changed: true, an array was made again (what reads it is bound again)
		bool UF_API updateScene( SceneId, bool emitters = true ); // emitters: the path tracer samples them
		// what the last update moved: whether any is within the sphere (xyz, radius); whether anything moved
		bool UF_API changedWithin( SceneId, const pod::Vector4f& sphere );
		bool UF_API movedLastUpdate( SceneId );
		// rows the GI voxelizes each frame (not still, stopping light) and their triangles
		void UF_API dynamicRows( SceneId, uf::stl::vector<uint32_t>& rows, uf::stl::vector<uint32_t>& triangles );
		// the editor's outline round objects (the "outline" post pass: `selected`, `count` filled in)
		bool UF_API outlineObjects( ViewId, const uf::stl::vector<ObjectId>&, PostParams values );
		// the renderer went (lost): every scene's layout forgotten, its objects added again by the engine
		void UF_API forgetScenes();
		// a copy of what a scene's arrays hold, as laid out at its last update (tests, the console)
		struct SceneArrays {
			uf::stl::vector<pod::Instance> instances;
			uf::stl::vector<pod::DrawCommand> drawCommands;
			uf::stl::vector<pod::Instance::Object> objects;
			uf::stl::vector<pod::Matrix4f> joints;
		};
		SceneArrays UF_API sceneArrays( SceneId );
	}
}
