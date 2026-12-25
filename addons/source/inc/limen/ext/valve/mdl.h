#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's mass in kg, its surface over its materials', its collider's mass centre; `read`: a model was read into it
		struct LIMEN_API ModelBody { float mass = 0; limen::stl::string surface; bool centered = false; pod::Vector3f center = {}; bool read = false; };
		// a model's meshes into a map's import: per body part the one `body` picks, materials from skin family `skin`, the mesh named by mdlVariant
		bool LIMEN_API loadMdl( limen::graph::ImportContext& import, const limen::stl::string& filename, int32_t body = 0, int32_t skin = 0, ModelBody* modelBody = NULL );
		// a model's mesh name for a body and skin: the filename for 0 and 0
		limen::stl::string LIMEN_API mdlVariant( const limen::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void LIMEN_API readMdl( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// a sequence of a model (not of what it includes): its name, its activity (ACT_VM_RELOAD), and how long it plays (Source's SequenceDuration)
		struct LIMEN_API Sequence { limen::stl::string name, activity; float seconds = 0; };
		// a model's own sequences, in order; false: none read
		bool LIMEN_API mdlSequences( const limen::stl::string& filename, limen::stl::vector<Sequence>& out );
		// a place on a model (its $attachment: a view model's muzzle), on a bone: where from it, in the engine's axes and metres
		struct LIMEN_API Attachment { limen::stl::string name, bone; pod::Vector3f position = {}; };
		// a model's own attachments, in order; false: none read
		bool LIMEN_API mdlAttachments( const limen::stl::string& filename, limen::stl::vector<Attachment>& out );
	}
}