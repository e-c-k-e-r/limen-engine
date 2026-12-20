#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace NavBehavior {
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { MESH = 1 }; // its mesh, read again
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// the scene's navigation mesh (uf/engine/nav/nav.h) read from its file, where characters ask for a way
		// goes on the entity with the map's graph or any in the scene, the mesh is in the map's space
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				uf::stl::string file = "";
				float radius = 0.3f;
				struct {
					bool draw = false;
					float range = 25.0f;
				} debug;
			} settings;
			uf::nav::Mesh mesh;
			// mesh made of the physics world (`nav build`), kept until `nav use generated`
			uf::nav::Mesh generated;
			std::shared_ptr<uf::nav::Builder> builder;
			bool autoBuilt = false;
			uint32_t waited = 0;
			struct {
				float height = 1.8f, radius = 0.3f, step = 0.45f, slope = 0.7f;
				float top = 0.0f, bottom = 0.0f;
				double started = 0.0;
			} build;
			uf::stl::string source = ""; // what its mesh is read from: its file, else what its graph says (its packed mesh, else its file)
			uf::stl::string loaded = "";
			uf::stl::string error = "";
			size_t host = 0;
			uf::nav::World world; // the host graph's nav keys, read once it has nodes
			bool worldRead = false;
			uf::nav::Path shown;

			static const uf::property::Table& properties();
		);

		// Where the mesh of the scene is, if it has one (the first that was made)
		bool UF_API available();
		// route between two points, false without a mesh or area at either end
		bool UF_API route( const pod::Vector3f& from, const pod::Vector3f& to, uf::nav::Path& path );
		// The place (the room's name) of the area that a point of the world is on, "" for none
		uf::stl::string UF_API placeAt( const pod::Vector3f& at );
		// nearest area middle of a place to a point
		// where a house's bed or chair is, and the yaw to face
		bool UF_API furniture( const uf::stl::string& place, const uf::stl::string& kind, pod::Vector3f& at, float& yaw );
		bool UF_API placeTarget( const pod::Vector3f& from, const uf::stl::string& place, pod::Vector3f& at );
		// y of the mesh surface under a point, within `above` over and `below` under
		bool UF_API floorAt( const pod::Vector3f& at, float above, float below, float& y );
		// a point not near a wall, in an area of the place (any when ""), areas weighed by size; `random` is three numbers in [0, 1)
		// false if there is no such place
		bool UF_API randomPoint( const uf::stl::string& place, const float random[3], pod::Vector3f& at );
		// The names of the places of the map
		uf::stl::vector<uf::stl::string> UF_API places();
	}
}
