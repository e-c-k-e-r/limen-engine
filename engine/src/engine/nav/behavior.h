#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/nav/nav.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace NavBehavior {
		// property change flags
		enum Changes : uint32_t { MESH = 1 }; // reread the mesh
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// the scene's navigation mesh, where characters ask for a way
		// on the map's root or any entity of the scene; the mesh is in the map's space
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				limen::stl::string file = "";
				float radius = 0.3f;
				float snap = 3.0f; // metres an end of a way may be off the mesh, met at its nearest area (a node graph's are far apart)
				struct {
					bool draw = false;
					float range = 25.0f;
				} debug;
			} settings;
			limen::nav::Mesh mesh;
			// built from the physics world by `nav build`, held until `nav use generated`
			limen::nav::Mesh generated;
			std::shared_ptr<limen::nav::Builder> builder;
			bool autoBuilt = false;
			uint32_t waited = 0;
			struct {
				float height = 1.8f, radius = 0.3f, step = 0.45f, slope = 0.7f;
				float top = 0.0f, bottom = 0.0f;
				double started = 0.0;
			} build;
			limen::stl::string source = ""; // its file, else the root's packed mesh, else the root's file
			limen::stl::string loaded = "";
			limen::stl::string error = "";
			size_t host = 0;
			limen::nav::World world; // the host root's nav keys, read once it has nodes
			bool worldRead = false;
			limen::nav::Path shown;
			// links walkers found they could not get along (a rail the game's node graph links across), by their areas, until when
			limen::stl::unordered_map<uint64_t, double> blocked;

			static const limen::property::Table& properties();
		);

		// the scene has a mesh; the first one loaded wins
		bool LIMEN_API available();
		// false without a mesh or an area at either end; the way kept `radius` m off the ends of the edges it crosses (a body's: 0, the mesh's own).
		// `body`: the walker's, at `from` (its feet), swept to see which area an end off the mesh reaches (a rail's bars stop it, not a ray)
		bool LIMEN_API route( const pod::Vector3f& from, const pod::Vector3f& to, limen::nav::Path& path, float radius = 0.0f, const pod::PhysicsBody* body = nullptr );
		// a body walks straight from where it is, its feet at `from`, to `to`: nothing of the world in its way (swept a little over the floor, the
		// doors walkers open let by) and a floor under the line all the way within `step` of it (Source's local route: CAI_MoveProbe's ground move)
		bool LIMEN_API walks( const pod::PhysicsBody& body, const pod::Vector3f& from, const pod::Vector3f& to, float step );
		// a link from one area to another a walker could not get along, not taken by a way for `seconds` (Source's MarkCurWaypointFailedLink: 4 s)
		void LIMEN_API block( int32_t from, int32_t to, float seconds );
		// room name of the area under a point, "" for none
		limen::stl::string LIMEN_API placeAt( const pod::Vector3f& at );
		// a house's bed or chair, and the yaw to face
		bool LIMEN_API furniture( const limen::stl::string& place, const limen::stl::string& kind, pod::Vector3f& at, float& yaw );
		// nearest area middle of a place to a point
		bool LIMEN_API placeTarget( const pod::Vector3f& from, const limen::stl::string& place, pod::Vector3f& at );
		// y of the mesh surface under a point, within `above` over and `below` under
		bool LIMEN_API floorAt( const pod::Vector3f& at, float above, float below, float& y );
		// a point away from walls in the place, any when "", areas weighed by size; `random` is three numbers in [0, 1)
		// false if there is no such place
		bool LIMEN_API randomPoint( const limen::stl::string& place, const float random[3], pod::Vector3f& at );
		// the map's place names
		limen::stl::vector<limen::stl::string> LIMEN_API places();
	}
}
