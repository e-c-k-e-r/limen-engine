#pragma once

// the indirection the shaders read through, laid out by the renderer per scene: objects (OBJECTS), their rows (INSTANCES, one per draw of
// their mesh), joints (JOINTS), each mesh's draw commands. the engine names objects by ObjectId and never sees a place
#include <limen/utils/renderer/backend.h>
#include <limen/utils/renderer/material.h>
#include <limen/utils/mesh/mesh.h>

namespace limen {
	namespace renderer {
		typedef uint32_t ObjectId;

		// a mesh's draws in a scene, copied: the engine keeps its own for streaming; set again when they change
		void LIMEN_API setDraws( SceneId, MeshId, const limen::stl::vector<pod::Primitive>& draws );
		// its graphic exists while it has objects, with the first state given
		void LIMEN_API drawMesh( SceneId, MeshId, const DrawState& );
		// not drawn, every scene's; its objects keep their rows
		void LIMEN_API undrawMesh( MeshId );
		bool LIMEN_API meshDrawn( SceneId, MeshId );

		// a slot in OBJECTS, a row per draw, `joints` matrices; still: not what moves for the GI
		ObjectId LIMEN_API addObject( SceneId, MeshId, uint32_t joints = 0, bool still = false, bool shadowless = false );
		void LIMEN_API removeObject( ObjectId );
		void LIMEN_API setObject( ObjectId, const pod::Instance::Object& );
		void LIMEN_API setJoints( ObjectId, const pod::Matrix4f* joints, size_t count );
		// its vertices' baked light (VRAD's per-vertex lighting of a static prop), RGBE (limen::quant::encodeRGBE) a key: a vertex's is the one its st's x
		// names; it is lit by it as a lightmapped surface by its lightmap. None (count 0) lets it go
		void LIMEN_API setVertexLight( ObjectId, const uint32_t* colors, size_t count );
		// the cube map (a texture's place, -1: none) its rows reflect where their draw has none of its own: its nearest reflection probe
		void LIMEN_API setProbe( ObjectId, int32_t texture );
		void LIMEN_API setHidden( ObjectId, bool );
		bool LIMEN_API isHidden( ObjectId );
		size_t LIMEN_API hiddenObjects( SceneId );

		void LIMEN_API setMaterials( SceneId, const limen::stl::vector<pod::Material>& );
		void LIMEN_API setTextures( SceneId, const limen::stl::vector<pod::Texture>& );

		// lays out and uploads what changed; true if an array was reallocated and its readers must rebind
		bool LIMEN_API updateScene( SceneId, bool emitters = true ); // emitters: the path tracer samples them
		// what the last update moved: whether any is within the sphere (xyz, radius); whether anything moved
		bool LIMEN_API changedWithin( SceneId, const pod::Vector4f& sphere );
		bool LIMEN_API movedLastUpdate( SceneId );
		// rows the GI voxelizes each frame (not still, stopping light) and their triangles
		void LIMEN_API dynamicRows( SceneId, limen::stl::vector<uint32_t>& rows, limen::stl::vector<uint32_t>& triangles );
		// the editor's outline round objects (the "outline" post pass: `selected`, `count` filled in)
		bool LIMEN_API outlineObjects( ViewId, const limen::stl::vector<ObjectId>&, PostParams values );
		// what a view sees through portals (ViewPortals, each frame before setCamera): its ghosts' objects named by ObjectId, made their rows here (one not
		// there is left out)
		void LIMEN_API setPortals( ViewId, ViewPortals portals );
		// what each eye of a view may see of its scene by the world's own visibility (ViewSeen, each frame after setPortals), where the backend takes it
		bool LIMEN_API takesSeen();
		void LIMEN_API setSeen( ViewId, const ViewSeen& );
		// the renderer was lost: every scene's layout is forgotten and the engine adds its objects again
		void LIMEN_API forgetScenes();
		// a copy of what a scene's arrays hold, as laid out at its last update (tests, the console)
		struct SceneArrays {
			limen::stl::vector<pod::Instance> instances;
			limen::stl::vector<pod::DrawCommand> drawCommands;
			limen::stl::vector<pod::Instance::Object> objects;
			limen::stl::vector<pod::Matrix4f> joints;
			limen::stl::vector<uint32_t> vertexLights;
		};
		SceneArrays LIMEN_API sceneArrays( SceneId );
	}
}
