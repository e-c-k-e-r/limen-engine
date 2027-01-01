#pragma once

#include <limen/config.h>
#include <limen/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// a model's mass in kg, its surface over its materials', its collider's mass centre, its solid's damping (its .phy's, per second: linear, of its
		// turn); `read`: a model was read into it
		struct ModelBody { float mass = 0; limen::stl::string surface; bool centered = false; pod::Vector3f center = {}; float damping = 0, rotdamping = 0; bool read = false; int32_t contents = 0; /* its QC's $contents (CONTENTS_GRATE 0x8: a fence) */ pod::Vector3f carryAngles = { NAN, NAN, NAN }; /* its $keyvalues' physgun_interactions preferred_carryangles, "p y r" (a car battery's) */ };
		// a model's meshes into a map's import: per body part the one `body` picks, materials from skin family `skin`, the mesh named by mdlVariant
		bool loadMdl( limen::graph::ImportContext& import, const limen::stl::string& filename, int32_t body = 0, int32_t skin = 0, ModelBody* modelBody = NULL );
		// a static prop's VRAD lighting (its map's sp_<n>.vhv) as the light of each of its model's drawn vertices (of `body` at `lod`, as loadMdl reads
		// them), by the key readMdl puts in a vertex's st's x: RGBE (limen::quant::encodeRGBE), linear as the lightmaps; false if the file is not of
		// this model or is laid out otherwise
		bool mdlVertexLight( const limen::stl::string& filename, int32_t body, int32_t lod, const limen::stl::vector<uint8_t>& vhv, limen::stl::vector<uint32_t>& out );
		// a model's mesh name for a body and skin: the filename for 0 and 0
		limen::stl::string mdlVariant( const limen::stl::string& filename, int32_t body, int32_t skin );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void readMdl( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// a sequence of a model (not of what it includes): its name, its activity (ACT_VM_RELOAD), how long it plays (Source's SequenceDuration), and the
		// sounds its events play (AE_CL_PLAYSOUND: a sound script's name), seconds into it
		struct Sequence {
			struct Sound { float seconds = 0; limen::stl::string name; bool stop = false; }; // (stop: AE_CL_STOPSOUND, the playing one stopped)
			limen::stl::string name, activity;
			float seconds = 0;
			limen::stl::vector<Sound> sounds;
			// its events that fire its script's OnScriptEventXX (SCRIPT_EVENT_FIREEVENT, 1003: XX its options), seconds into it
			struct Fired { float seconds = 0; int32_t number = 0; };
			limen::stl::vector<Fired> fired;
		};
		// a model's own sequences, in order; false: none read
		bool mdlSequences( const limen::stl::string& filename, limen::stl::vector<Sequence>& out );
		// a place on a model (its $attachment: a view model's muzzle), on a bone: where from it, in the engine's axes and metres; and where in the model
		// at rest (its bones as they were made), and the way its +x goes there (Source's forward: a muzzle's shots)
		struct Attachment { limen::stl::string name, bone; pod::Vector3f position = {}, place = {}, way = {}; pod::Quaternion<> turn = { 0, 0, 0, 1 }; }; // turn: on its bone, as position is
		// a model's own attachments, in order; false: none read
		bool mdlAttachments( const limen::stl::string& filename, limen::stl::vector<Attachment>& out );
		// the bones its keyvalues' bone_followers name, whose solids its animation moves (a prop_dynamic's moving parts), in order; none: empty
		limen::stl::vector<limen::stl::string> mdlFollowers( const limen::stl::string& filename );
		// how many solids its .phy has (a prop's one, a ragdoll's or a follower's by bone); 0 none
		int32_t phySolids( const limen::stl::string& filename );
		// IVP solids (a .phy's, a map's PHYSCOLLIDE's: each its bytes) as one collider mesh, a draw per convex piece, metres at `scale`: `centered`,
		// about the first's mass centre (`center`), else where they are. False: none read
		bool LIMEN_API colliderMesh( const limen::stl::vector<std::pair<const uint8_t*, size_t>>& solids, float scale, bool centered, limen::Mesh& mesh, pod::Vector3f* center = nullptr );
	}
}