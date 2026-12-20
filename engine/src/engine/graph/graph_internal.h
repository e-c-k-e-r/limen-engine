#pragma once


#include <uf/engine/graph/graph.h>
#include <uf/utils/image/image.h>

#include <limits>
#include <utility>

namespace graphdetail {
	constexpr uf::renderer::ObjectId OBJECT_GIVEN_BACK = uf::graph::OBJECT_GIVEN_BACK;

	struct TextureDescriptor {
		bool srgb = false;
		bool rgbe = false; // a lightmap's
		size_t layers = 1;
		size_t references = 0;
		bool cube = false;
		uint8_t level = 255;
	};

	bool releaseNode( pod::Graph& graph, pod::Node& node, bool say );

	// place of an image among its own kind (2D or cube), which is a texture's `index`
	int32_t placeAmongKind( pod::Graph::Storage& storage, const uf::stl::string& image );
	size_t imageSlots( pod::Graph::Storage& storage, uf::renderer::TextureKind kind );
	// where a new image goes: a given-back place of its kind, else after the last
	pod::ImageTexture& putImage( pod::Graph::Storage& storage, const uf::stl::string& name, uf::renderer::TextureKind kind );

	void widenIndices( uf::Mesh& mesh );
	uf::Image halvedTimes( const uf::Image& image, int times ); // (a streamed image's detail level)
	// what the renderer is given of a graph's image (at a detail: halved that many times): as it is, unless it draws the Dreamcast's images (caps.dtex)
	// and this is not one: then what the Dreamcast gets of it, as an export of it holds (ext::texconv::dreamcast; where there is no converter, the
	// Dreamcast's own, its size alone); `scratch` holds what was made
	const uf::Image& drawnImage( const uf::Image& image, const uf::renderer::TextureDesc& desc, int detail, uf::Image& scratch );

	// skins of a cache, in order; a skin that more than one node has is written once for each so a name can repeat
	// the first is read; a later one in its place would free the matrices that the first's read is for
	void decodeSkins( ext::json::Value& skins, pod::Graph& graph, const uf::stl::string& key );

	void meshArrived( pod::Graph& graph, int32_t meshID );
	// the renderer's mesh of a key, registered on first ask
	uf::renderer::MeshId meshIdOf( pod::Graph::Storage& storage, const uf::stl::string& key );
	// a node entity's object (its mesh's draws given at the next tick), put where the entity is each tick; storage locked
	uf::renderer::ObjectId addObject( pod::Graph& graph, pod::Node& node, uf::Object& entity, const pod::Instance::Object& value, bool follows );
	void removeObject( pod::Graph::Storage& storage, uf::renderer::ObjectId object );
	// its mesh drawn in the scene, as its graph's settings and its overrides say
	void drawMesh( pod::Graph& graph, uf::Object& entity );
	// touched keys' draws, materials and textures given to the renderer; storage locked
	void sendDraws( pod::Graph::Storage& storage );
}
