#pragma once


#include <uf/engine/graph/graph.h>
#include <uf/utils/image/image.h>

#include <limits>
#include <utility>

namespace graphdetail {

	struct TextureDescriptor {
		bool srgb = false;
		bool rgbe = false; // a lightmap's
		size_t layers = 1;
		size_t references = 0;
		bool cube = false;
		uint8_t level = 255;
	};

	bool releaseNode( uf::graph::Instance& instance, const pod::Node& node, bool say );
	// a share of each name a model lists (what uf::graph::release gives back), for another graph that takes it; none when one of them is gone from the
	// registry (false); registry locked
	bool share( uf::graph::Resources& resources, const uf::graph::Model& model );
	// a graph read from its source streams none of it (a saved one's streams as said)
	void unstreamed( uf::graph::Streaming& streams );
	// an instance's draw and light defaults, on its root, as what it is said to be says them (what it does not say: their defaults)
	void readDefaults( uf::Object& root );
	// the entity an instance is on now, what its nodes' entities' Parts name (the loader's root of its own while staged, its entity's once entered): what
	// work that comes back later (a reload's reads) finds it by; none: no entity of it is made
	uf::Object* rootOf( const uf::graph::Instance& instance );

	// where a part of a model is in its files, by its name (none: an empty place, not one put in the model)
	template<typename T>
	const T& streamOf( const uf::stl::unordered_map<uf::stl::string, T>& streams, const uf::stl::string& key ) {
		static const T none;
		const auto found = streams.find( key );
		return found != streams.end() ? found->second : none;
	}

	// place of an image among its own kind (2D or cube), which is a texture's `index`
	int32_t placeAmongKind( uf::graph::Resources& resources, const uf::stl::string& image );
	size_t imageSlots( uf::graph::Resources& resources, uf::renderer::TextureKind kind );
	// where a new image goes: a given-back place of its kind, else after the last
	pod::ImageTexture& putImage( uf::graph::Resources& resources, const uf::stl::string& name, uf::renderer::TextureKind kind );

	void widenIndices( uf::Mesh& mesh );
	uf::Image halvedTimes( const uf::Image& image, int times ); // (a streamed image's detail level)
	// what the renderer is given of a graph's image (at a detail: halved that many times): as it is, unless it draws the Dreamcast's images (caps.dtex)
	// and this is not one: then what the Dreamcast gets of it, as an export of it holds (ext::texconv::dreamcast; where there is no converter, the
	// Dreamcast's own, its size alone); `scratch` holds what was made
	const uf::Image& drawnImage( const uf::Image& image, const uf::renderer::TextureDesc& desc, int detail, uf::Image& scratch );

	// skins of a cache, in order; a skin that more than one node has is written once for each so a name can repeat
	// the first is read; a later one in its place would free the matrices that the first's read is for
	void decodeSkins( const uf::stl::vector<uf::graph::Manifest::Skin>& skins, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& key );

	void meshArrived( uf::Object& root, int32_t meshID );
	// the renderer's mesh of a key, registered on first ask
	uf::renderer::MeshId meshIdOf( uf::graph::Drawn& drawn, const uf::graph::Resources& resources, const uf::stl::string& key );
	// a node entity's object (its mesh's draws given at the next tick), put where the entity is each tick; registry locked
	uf::renderer::ObjectId addObject( uf::Object& root, const pod::Node& node, uf::Object& entity, const pod::Instance::Object& value, bool follows );
	void removeObject( uf::graph::Residency& residency, uf::renderer::ObjectId object );
	// its mesh drawn in the scene, as its instance's draw defaults and its overrides say
	void drawMesh( uf::Object& root, uf::Object& entity );
	// a node entity's mesh drawn as it is now (drawn already: its buffers again), where its instance draws; what of a reload is its object's
	void drawNode( uf::Object& root, const pod::Node& node, uf::Object& entity );
}
