#pragma once

#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/behavior.h>
#include <uf/ext/valve/vtf.h>

#include <optional>

namespace impl {
	// a hammer unit is an inch (the 72 unit player is 1.83 m), maps, props and models all use it
	const float sourceToMeters = 0.0254f;
	
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	// three numbers of a key's text, "x y z" or "p y r"; missing ones 0
	pod::Vector3f triple( const uf::stl::string& text );

	inline pod::Vector3f convertPos( const pod::Vector3f& vertex, float scale = impl::sourceToMeters ) {
		return pod::Vector3f{ -vertex.y, vertex.z, vertex.x } * scale;
	}

	size_t addMaterial( uf::graph::ImportContext& import, const uf::stl::string& name, int32_t& textureID );
	// the map's water volumes, fogged once their liquid's material is read; `sky`: the cube map its surface reflects
	struct Water {
		int32_t node = -1;
		uf::stl::vector<uf::ObjectBehavior::Medium> media;
		uf::stl::vector<uint8_t> fogged;
		uf::stl::string sky;
	};
	// each material's vmt, read once an import: it is asked at several steps; NULL when it cannot be read
	struct Vmts {
		uf::stl::unordered_map<uf::stl::string, std::optional<ext::valve::Vmt>> read;
		const ext::valve::Vmt* of( const uf::stl::string& material );
	};
	void loadMaterialImages( uf::graph::ImportContext& import, uf::graph::Resources& resources, Vmts& vmts, Water* water = NULL );
	// `sound.surfaces`: per material surface and event, from the game's surfaceproperties and sound scripts
	void describeSurfaces( uf::graph::ImportContext& import );
	inline size_t addMaterial( uf::graph::ImportContext& import, const uf::stl::string& name ) {
		int32_t textureID = -1;
		return impl::addMaterial( import, name, textureID );
	}
}