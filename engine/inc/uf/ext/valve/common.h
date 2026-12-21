#pragma once

#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/behavior.h>

namespace impl {
	// a hammer unit is an inch (the 72 unit player is 1.83 m), maps, props and models all use it
	const float sourceToMeters = 0.0254f;
	
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	template<typename T>
	T str2vec( uf::stl::string string ) {
		string = uf::string::replace(string, " ", ","); // replace spaces with commas
		string = FMT_FORMAT("[{}]", string); // wrap as an array
		ext::json::Value j; ext::json::decode( j, string ); // parse JSON string
		return uf::vector::decode( j, T{} ); // parse JSON object
	}

	inline pod::Vector3f convertPos( const pod::Vector3f& vertex, float scale = impl::sourceToMeters ) {
		return pod::Vector3f{ -vertex.y, vertex.z, vertex.x } * scale;
	}

	ext::json::Value processValue( const uf::stl::string& v ); // (a VMT's value: a number where it is one)
	uf::stl::string readString( std::ifstream& file );
	size_t addMaterial( uf::graph::ImportContext& graph, const uf::stl::string& name, int32_t& textureID );
	// the map's water volumes, fogged once their liquid's material is read; `sky`: the cube map its surface reflects
	struct Water {
		int32_t node = -1;
		uf::stl::vector<uf::ObjectBehavior::Medium> media;
		uf::stl::vector<uint8_t> fogged;
		uf::stl::string sky;
	};
	void loadMaterialImages( uf::graph::ImportContext& graph, uf::graph::Resources& resources, Water* water = NULL );
	// `sound.surfaces` for its materials' surfaces (uf::sound::Surfaces: VMT $surfaceprop or the model's), per event, from the game's surfaceproperties
	// and sound scripts (uf::graph::soundOf)
	void describeSurfaces( uf::graph::ImportContext& graph );
	inline size_t addMaterial( uf::graph::ImportContext& graph, const uf::stl::string& name ) {
		int32_t textureID = -1;
		return impl::addMaterial( graph, name, textureID );
	}
}