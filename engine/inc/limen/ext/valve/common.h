#pragma once

#include <limen/config.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/object/behavior.h>
#include <limen/ext/valve/vtf.h>
#include <limen/engine/graph/animated.h>

#include <optional>

namespace impl {
	// a hammer unit is an inch (the 72 unit player is 1.83 m), maps, props and models all use it
	const float sourceToMeters = 0.0254f;
	
	typedef limen::Meshlet_T<limen::graph::mesh::Skinned, uint32_t> Meshlet;

	// three numbers of a key's text, "x y z" or "p y r"; missing ones 0
	pod::Vector3f triple( const limen::stl::string& text );

	inline pod::Vector3f convertPos( const pod::Vector3f& vertex, float scale = impl::sourceToMeters ) {
		return pod::Vector3f{ -vertex.y, vertex.z, vertex.x } * scale;
	}

	size_t addMaterial( limen::graph::ImportContext& import, const limen::stl::string& name, int32_t& textureID );
	// the map's water volumes, fogged once their liquid's material is read; `sky`: the cube map its surface reflects
	struct Water {
		int32_t node = -1;
		limen::stl::vector<limen::ObjectBehavior::Medium> media;
		limen::stl::vector<uint8_t> fogged;
		limen::stl::string sky;
	};
	// each material's vmt, read once an import: it is asked at several steps; NULL when it cannot be read
	struct Vmts {
		limen::stl::unordered_map<limen::stl::string, std::optional<ext::valve::Vmt>> read;
		const ext::valve::Vmt* of( const limen::stl::string& material );
	};
	void loadMaterialImages( limen::graph::ImportContext& import, limen::graph::Resources& resources, Vmts& vmts, Water* water = NULL );
	// a texture's animation from its vmt's proxies, added to `animations`: an AnimatedTexture over $basetexture plays the image's frames (split into images
	// `<key>@frame<n>`), a TextureScroll over $basetexturetransform scrolls it
	void animateTexture( limen::graph::ImportContext& import, limen::graph::Resources& resources, const ext::valve::Vmt& vmt, const limen::stl::string& key, pod::Image& image, limen::stl::vector<limen::graph::TextureAnimation>& animations );
	// `sound.surfaces`: per material surface and event, from the game's surfaceproperties and sound scripts
	void describeSurfaces( limen::graph::ImportContext& import );
	inline size_t addMaterial( limen::graph::ImportContext& import, const limen::stl::string& name ) {
		int32_t textureID = -1;
		return impl::addMaterial( import, name, textureID );
	}
}