#pragma once


#include <limen/engine/graph/graph.h>
#include <limen/utils/image/image.h>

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

	bool releaseNode( limen::graph::Instance& instance, const pod::Node& node, bool verbose );
	// holds: the registry has every name a model lists; share: takes a reference to each for another graph, which limen::graph::release gives back
	// share is false and takes none when a name is gone; registry locked
	bool holds( const limen::graph::Resources& resources, const limen::graph::Model& model );
	bool share( limen::graph::Resources& resources, const limen::graph::Model& model );
	// limen::graph::enter, registry locked: uploads images, merges the import's resources into the registry and builds the model
	// enterScene sets the scene's sky, fog, surface sounds, skeleton and static grid slices
	void placeModel( limen::graph::ImportContext& import, limen::Component& holder );
	void enterScene( limen::Object& root );
	// a graph imported from source streams nothing; a saved one streams per its settings
	void unstreamed( limen::graph::Streaming& streams );
	// the instance's draw and light defaults from its description, on its root
	void readDefaults( limen::Object& root );

	// a part's file span by name; none: an empty span
	template<typename T>
	const T& streamOf( const limen::stl::unordered_map<limen::stl::string, T>& streams, const limen::stl::string& key ) {
		static const T none;
		const auto found = streams.find( key );
		return found != streams.end() ? found->second : none;
	}

	// a texture's `index`: the image's place among its kind, 2D or cube
	int32_t placeAmongKind( limen::graph::Resources& resources, const limen::stl::string& image );
	size_t imageSlots( limen::graph::Resources& resources, limen::renderer::TextureKind kind );
	// a freed slot of its kind, else after the last
	pod::ImageTexture& putImage( limen::graph::Resources& resources, const limen::stl::string& name, limen::renderer::TextureKind kind );

	void widenIndices( limen::Mesh& mesh );
	pod::Image halvedTimes( const pod::Image& image, int times ); // a streamed image's detail level
	// the image the renderer gets, halved `detail` times; with caps.dtex and a plain image, converted as an export would by ext::texconv::dreamcast
	// without a converter only the Dreamcast's size; `scratch` holds a converted result
	const pod::Image& drawnImage( const pod::Image& image, const limen::renderer::TextureDesc& desc, int detail, pod::Image& scratch );

	// a saved name as the reader names it: under its key, but limen::graph::Manifest::shared ones
	using Keyed = std::function<limen::stl::string( const limen::stl::string& )>;
	// skins of a cache, in order; a skin that more than one node has is written once for each so a name can repeat
	// the first is read; a later one in its place would free the matrices that the first's read is for
	void decodeSkins( const limen::stl::vector<limen::graph::Manifest::Skin>& skins, limen::graph::ImportContext& import, limen::graph::Model& model, const Keyed& keyed );

	void meshArrived( limen::Object& root, int32_t meshID );
	// the renderer's mesh of a key, registered on first ask
	limen::renderer::MeshId meshIdOf( limen::graph::Drawn& drawn, const limen::graph::Resources& resources, const limen::stl::string& key );
	// a node entity's renderer object, its mesh's draws given next tick, following the entity each tick; registry locked
	limen::renderer::ObjectId addObject( limen::Object& root, const pod::Node& node, limen::Object& entity, const pod::Instance::Object& value, bool follows );
	// the same from the entity's current state: place, colour, light and sky fog overrides; it follows when it can move: a body with mass, a skin,
	// or its draw defaults; registry locked
	limen::renderer::ObjectId addObject( limen::Object& root, const pod::Node& node, limen::Object& entity );
	bool follows( const limen::Object& root, const pod::Node& node, limen::Object& entity );
	// per the instance's draw defaults and the entity's overrides
	void drawMesh( limen::Object& root, limen::Object& entity );
	// already drawn: its buffers are uploaded again
	void drawNode( limen::Object& root, const pod::Node& node, limen::Object& entity );
}
