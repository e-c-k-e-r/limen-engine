#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/utils/renderer/backend.h>

#include <memory>
#include <optional>
#include <utility>

namespace uf {
	namespace graph {
		// an export's index of its graph, written by uf::graph::save: a folder's hand-editable graph.json or a pack's binary entry
		// defaults are what the JSON leaves out
		struct UF_API Manifest {
			// a span of a sibling file, length 0: all of it
			struct UF_API Range { uf::stl::string filename; size_t offset = 0, length = 0; static const uf::property::Table& properties(); };
			// names and the file of their structs; per entry, a separately written material's path and its surface, "" none
			// names are written without the model's key, which the reader prefixes, but `shared` ones
			struct UF_API Table {
				uf::stl::vector<uf::stl::string> names;
				uf::stl::string buffer;
				uf::stl::vector<uf::stl::string> paths, surfaces;
				static const uf::property::Table& properties();
			};
			// a whole file
			struct UF_API Blob { uf::stl::string buffer; static const uf::property::Table& properties(); };
			// lightmap layers from uf::lightmap::pack: each atlas's tiles, pixel lengths in `buffer` order
			struct UF_API LightLayers {
				struct UF_API Layer { int32_t id = 0; size_t length = 0; static const uf::property::Table& properties(); };
				struct UF_API Tile { uint32_t x = 0, y = 0, w = 0, h = 0; size_t base = 0; uf::stl::vector<Layer> layers; static const uf::property::Table& properties(); };
				struct UF_API Atlas { uf::stl::string image; uf::stl::vector<Tile> tiles; static const uf::property::Table& properties(); };
				uf::stl::vector<Atlas> atlases;
				uf::stl::vector<std::pair<int32_t, float>> levels; // [ id, level ]
				bool presetStyles = false;
				uf::stl::string buffer;
				static const uf::property::Table& properties();
			};
			struct UF_API Primitive { uf::stl::string name; size_t count = 0, offset = 0; static const uf::property::Table& properties(); };
			struct UF_API Image {
				struct UF_API Dtex : Range { uf::stl::string format; static const uf::property::Table& properties(); }; // Dreamcast layout
				uf::stl::string name;
				int32_t format = 0;
				uint32_t layers = 1;
				uf::stl::string key, filename; // key: a separately written material's, filename then its own
				size_t offset = 0, length = 0;
				std::optional<Dtex> dtex;
				bool cube = false, lightmap = false;
				uf::renderer::TextureAddress address = uf::renderer::TextureAddress::REPEAT; // its TextureDesc's, a glTF sampler's wrap
				uint8_t filter = 0xFF; // its source's own filter, a glTF sampler's: pod::ImageTexture::filter
				static const uf::property::Table& properties();
			};
			// a mesh as uf::Mesh lays it out: input attributes and buffers
			struct UF_API Descriptor {
				struct UF_API Quantization { uf::stl::vector<float> scale, offset; static const uf::property::Table& properties(); };
				size_t offset = 0, size = 0;
				int32_t format = 0;
				uf::stl::string name;
				int32_t type = 0;
				size_t components = 0;
				std::optional<Quantization> quantization;
				uf::stl::string encoding; // "octahedral", else plain
				static const uf::property::Table& properties();
			};
			struct UF_API Attribute { Descriptor descriptor; int32_t buffer = -1; size_t offset = 0, stride = 0, length = 0; static const uf::property::Table& properties(); };
			struct UF_API Input { size_t count = 0, first = 0, size = 0, offset = 0; uf::stl::vector<Attribute> attributes; static const uf::property::Table& properties(); };
			struct UF_API Inputs { Input vertex, index, instance, indirect; static const uf::property::Table& properties(); };
			// strip index and draw-command inputs and buffers, over the mesh's vertices
			struct UF_API Strip { uf::stl::string topology; Inputs inputs; uf::stl::vector<Range> buffers; static const uf::property::Table& properties(); };
			struct UF_API Body : Strip { uf::stl::string name; static const uf::property::Table& properties(); };
			struct UF_API Mesh : Body { std::optional<Body> min; std::optional<Strip> strip; static const uf::property::Table& properties(); };
			struct UF_API Bvh : Range { uf::stl::string name; std::optional<Range> strip; static const uf::property::Table& properties(); };
			struct UF_API Animation {
				struct UF_API Count { size_t count = 0, offset = 0, length = 0; static const uf::property::Table& properties(); };
				struct UF_API Sampler { uf::stl::string interpolator; Count inputs, outputs; static const uf::property::Table& properties(); };
				struct UF_API Channel { uf::stl::string path; int32_t node = 0; uint32_t sampler = 0; static const uf::property::Table& properties(); };
				uf::stl::string name;
				float start = 0, end = 1;
				uf::stl::string buffer;
				uf::stl::vector<Sampler> samplers;
				uf::stl::vector<Channel> channels;
				static const uf::property::Table& properties();
			};
			struct UF_API Skin {
				struct UF_API Matrices { uf::stl::string buffer; size_t count = 0, offset = 0, length = 0; static const uf::property::Table& properties(); };
				uf::stl::string name;
				uf::stl::vector<int32_t> joints;
				Matrices inverseBindMatrices;
				bool posed = false; // as pod::Skin
				static const uf::property::Table& properties();
			};
			// a clip the importer plays on one skin, uf::graph::Model::players; `once` holds at its end, else it loops
			// `once` rather than `loop` because the JSON form drops a false
			struct UF_API Player {
				uf::stl::string name; // key in `animations`
				int32_t skin = -1;
				float speed = 1.0f;
				float time = 0.0f; // start, seconds
				bool once = false;
				static const uf::property::Table& properties();
			};
			struct UF_API Node {
				int32_t skin = -1, mesh = -1, parent = -1;
				uf::stl::vector<int32_t> children;
				std::shared_ptr<const uf::description::Description> description; // not a property: the manifest reads and writes it
				static const uf::property::Table& properties();
			};

			std::shared_ptr<const uf::description::Description> imported; // the import's description, not a property
			Table materials, textures;
			Blob ambientProbes;
			LightLayers lightLayers;
			uf::stl::vector<Primitive> primitives;
			uf::stl::vector<Image> images;
			uf::stl::vector<Mesh> meshes, colliders;
			uf::stl::vector<Bvh> bvhs;
			uf::stl::map<uf::stl::string, Animation> animations; // by name
			uf::stl::vector<Skin> skins;
			uf::stl::vector<Player> players;
			uf::stl::vector<Node> nodes;
			Node root;
			// names its source left without the model's key (a game's material, texture and image paths, shared by what uses them): read as they are
			uf::stl::vector<uf::stl::string> shared;
			static const uf::property::Table& properties();

			// empty values left out; description paths are read relative to `root`; false: not an object
			ext::json::Value toJson() const;
			bool fromJson( const ext::json::Value&, const uf::stl::string& root = "" );
			// MAGIC, VERSION, properties, descriptions; false: not a manifest or another version, export it again
			uf::stl::vector<uint8_t> toBytes() const;
			bool fromBytes( const uf::stl::vector<uint8_t>& );
		};
		// a pack entry's bytes or a JSON file, description paths relative to `root`; false: missing or `refused`, an older form to export again
		bool UF_API readManifest( const uf::stl::string& filename, Manifest&, const uf::stl::string& root = "", bool* refused = NULL );
	}
}
