#pragma once


#include <uf/engine/graph/graph.h>
#include <uf/utils/image/image.h>

#include <limits>
#include <utility>

namespace graphdetail {

	struct TextureDescriptor {
		bool srgb = false;
		bool rgbe = false; // lightmaps
		size_t layers = 1;
		size_t references = 0;
		bool cube = false;
		uint8_t level = 255;
	};

	bool releaseNode( uf::graph::Instance& instance, const pod::Node& node, bool verbose );
	// holds: the registry has every name a model lists; share: takes a reference to each for another graph, which uf::graph::release gives back
	// share is false and takes none when a name is gone; registry locked
	bool holds( const uf::graph::Resources& resources, const uf::graph::Model& model );
	bool share( uf::graph::Resources& resources, const uf::graph::Model& model );
	// uf::graph::enter, registry locked: uploads images, merges the import's resources into the registry and builds the model
	// enterScene sets the scene's sky, fog, surface sounds, skeleton and static grid slices
	void placeModel( uf::graph::ImportContext& import, uf::Component& holder );
	void enterScene( uf::Object& root );
	// a graph imported from source streams nothing; a saved one streams per its settings
	void unstreamed( uf::graph::Streaming& streams );
	// the instance's draw and light defaults from its description, on its root
	void readDefaults( uf::Object& root );

	// a part's file span by name; none: an empty span
	template<typename T>
	const T& streamOf( const uf::stl::unordered_map<uf::stl::string, T>& streams, const uf::stl::string& key ) {
		static const T none;
		const auto found = streams.find( key );
		return found != streams.end() ? found->second : none;
	}

	// a texture's `index`: the image's place among its kind, 2D or cube
	int32_t placeAmongKind( uf::graph::Resources& resources, const uf::stl::string& image );
	size_t imageSlots( uf::graph::Resources& resources, uf::renderer::TextureKind kind );
	// a freed slot of its kind, else after the last
	pod::ImageTexture& putImage( uf::graph::Resources& resources, const uf::stl::string& name, uf::renderer::TextureKind kind );

	void widenIndices( uf::Mesh& mesh );
	pod::Image halvedTimes( const pod::Image& image, int times ); // a streamed image's detail level
	// the image the renderer gets, halved `detail` times; with caps.dtex and a plain image, converted as an export would by ext::texconv::dreamcast
	// without a converter only the Dreamcast's size; `scratch` holds a converted result
	const pod::Image& drawnImage( const pod::Image& image, const uf::renderer::TextureDesc& desc, int detail, pod::Image& scratch );

	// a saved name as the reader names it: under its key, but uf::graph::Manifest::shared ones
	using Keyed = std::function<uf::stl::string( const uf::stl::string& )>;
	// skins of a cache, in order; a skin that more than one node has is written once for each so a name can repeat
	// the first is read; a later one in its place would free the matrices that the first's read is for
	void decodeSkins( const uf::stl::vector<uf::graph::Manifest::Skin>& skins, uf::graph::ImportContext& import, uf::graph::Model& model, const Keyed& keyed );

	void meshArrived( uf::Object& root, int32_t meshID );
	// the renderer's mesh of a key, registered on first ask
	uf::renderer::MeshId meshIdOf( uf::graph::Drawn& drawn, const uf::graph::Resources& resources, const uf::stl::string& key );
	// a node entity's renderer object, its mesh's draws given next tick, following the entity each tick; registry locked
	uf::renderer::ObjectId addObject( uf::Object& root, const pod::Node& node, uf::Object& entity, const pod::Instance::Object& value, bool follows );
	// the same from the entity's current state: place, colour, light and sky fog overrides; it follows when it can move: a body with mass, a skin,
	// or its draw defaults; registry locked
	uf::renderer::ObjectId addObject( uf::Object& root, const pod::Node& node, uf::Object& entity );
	bool follows( const uf::Object& root, const pod::Node& node, uf::Object& entity );
	// per the instance's draw defaults and the entity's overrides
	void drawMesh( uf::Object& root, uf::Object& entity );
	// already drawn: its buffers are uploaded again
	void drawNode( uf::Object& root, const pod::Node& node, uf::Object& entity );
}
