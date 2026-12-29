#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/map.h>
#include <limen/engine/property/property.h>
#include <limen/engine/animation/clip.h>
#include <limen/engine/description/description.h>
#include <limen/utils/renderer/backend.h>

#include <memory>
#include <optional>
#include <utility>

namespace limen {
	namespace graph {
		// an export's index of its graph, written by limen::graph::save: a folder's hand-editable graph.json or a pack's binary entry
		// defaults are what the JSON leaves out
		struct LIMEN_API Manifest {
			// a span of a sibling file, length 0: all of it
			struct LIMEN_API Range { limen::stl::string filename; size_t offset = 0, length = 0; static const limen::property::Table& properties(); };
			// names and the file of their structs; per entry, a separately written material's path and its surface, "" none
			// names are written without the model's key, which the reader prefixes, but `shared` ones
			struct LIMEN_API Table {
				limen::stl::vector<limen::stl::string> names;
				limen::stl::string buffer;
				limen::stl::vector<limen::stl::string> paths, surfaces;
				static const limen::property::Table& properties();
			};
			// a whole file
			struct LIMEN_API Blob { limen::stl::string buffer; static const limen::property::Table& properties(); };
			// lightmap layers from limen::lightmap::pack: each atlas's tiles, pixel lengths in `buffer` order
			struct LIMEN_API LightLayers {
				struct LIMEN_API Layer { int32_t id = 0; size_t length = 0; static const limen::property::Table& properties(); };
				struct LIMEN_API Tile { uint32_t x = 0, y = 0, w = 0, h = 0; size_t base = 0; limen::stl::vector<Layer> layers; static const limen::property::Table& properties(); };
				struct LIMEN_API Atlas { limen::stl::string image; limen::stl::vector<Tile> tiles; static const limen::property::Table& properties(); };
				limen::stl::vector<Atlas> atlases;
				limen::stl::vector<std::pair<int32_t, float>> levels; // [ id, level ]
				bool presetStyles = false;
				limen::stl::string buffer;
				static const limen::property::Table& properties();
			};
			struct LIMEN_API Primitive { limen::stl::string name; size_t count = 0, offset = 0; static const limen::property::Table& properties(); };
			struct LIMEN_API Image {
				struct LIMEN_API Dtex : Range { limen::stl::string format; static const limen::property::Table& properties(); }; // Dreamcast layout
				limen::stl::string name;
				int32_t format = 0;
				uint32_t layers = 1;
				limen::stl::string key, filename; // key: a separately written material's, filename then its own
				size_t offset = 0, length = 0;
				std::optional<Dtex> dtex;
				bool cube = false, lightmap = false;
				limen::renderer::TextureAddress address = limen::renderer::TextureAddress::REPEAT; // its TextureDesc's, a glTF sampler's wrap
				uint8_t filter = 0xFF; // its source's own filter, a glTF sampler's: pod::ImageTexture::filter
				static const limen::property::Table& properties();
			};
			// a mesh as limen::Mesh lays it out: input attributes and buffers
			struct LIMEN_API Descriptor {
				struct LIMEN_API Quantization { limen::stl::vector<float> scale, offset; static const limen::property::Table& properties(); };
				size_t offset = 0, size = 0;
				int32_t format = 0;
				limen::stl::string name;
				int32_t type = 0;
				size_t components = 0;
				std::optional<Quantization> quantization;
				limen::stl::string encoding; // "octahedral", else plain
				static const limen::property::Table& properties();
			};
			struct LIMEN_API Attribute { Descriptor descriptor; int32_t buffer = -1; size_t offset = 0, stride = 0, length = 0; static const limen::property::Table& properties(); };
			struct LIMEN_API Input { size_t count = 0, first = 0, size = 0, offset = 0; limen::stl::vector<Attribute> attributes; static const limen::property::Table& properties(); };
			struct LIMEN_API Inputs { Input vertex, index, instance, indirect; static const limen::property::Table& properties(); };
			// strip index and draw-command inputs and buffers, over the mesh's vertices
			struct LIMEN_API Strip { limen::stl::string topology; Inputs inputs; limen::stl::vector<Range> buffers; static const limen::property::Table& properties(); };
			struct LIMEN_API Body : Strip { limen::stl::string name; static const limen::property::Table& properties(); };
			struct LIMEN_API Mesh : Body { std::optional<Body> min; std::optional<Strip> strip; static const limen::property::Table& properties(); };
			struct LIMEN_API Bvh : Range { limen::stl::string name; std::optional<Range> strip; static const limen::property::Table& properties(); };
			struct LIMEN_API Animation {
				struct LIMEN_API Count { size_t count = 0, offset = 0, length = 0; static const limen::property::Table& properties(); };
				struct LIMEN_API Sampler { limen::stl::string interpolator; Count inputs, outputs; static const limen::property::Table& properties(); };
				struct LIMEN_API Channel { limen::stl::string path; int32_t node = 0; uint32_t sampler = 0; static const limen::property::Table& properties(); };
				limen::stl::string name;
				float start = 0, end = 1;
				limen::stl::string buffer;
				limen::stl::vector<Sampler> samplers;
				limen::stl::vector<Channel> channels;
				pod::clip::Grid grid; bool additive = false, local = false; limen::stl::vector<float> weights; limen::stl::vector<pod::clip::Layer> layers; // as pod::Animation's
				limen::stl::vector<pod::Vector4f> motion; // as pod::Animation's
				static const limen::property::Table& properties();
			};
			struct LIMEN_API Skin {
				struct LIMEN_API Matrices { limen::stl::string buffer; size_t count = 0, offset = 0, length = 0; static const limen::property::Table& properties(); };
				limen::stl::string name;
				limen::stl::vector<int32_t> joints;
				Matrices inverseBindMatrices;
				bool posed = false; // as pod::Skin
				static const limen::property::Table& properties();
			};
			// a clip the importer plays on one skin, limen::graph::Model::players; `once` holds at its end, else it loops
			// `once` rather than `loop` because the JSON form drops a false
			struct LIMEN_API Player {
				limen::stl::string name; // key in `animations`
				int32_t skin = -1;
				float speed = 1.0f;
				float time = 0.0f; // start, seconds
				bool once = false;
				static const limen::property::Table& properties();
			};
			struct LIMEN_API Node {
				int32_t skin = -1, mesh = -1, parent = -1;
				limen::stl::vector<int32_t> children;
				const limen::description::Description* description = nullptr; // not a property: the manifest reads and writes it; owned by `descriptions`
				static const limen::property::Table& properties();
			};

			const limen::description::Description* imported = nullptr; // the import's description, not a property; owned by `descriptions`
			// owns the descriptions its import and nodes read from and write to
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> descriptions;
			Table materials, textures;
			Blob ambientProbes;
			LightLayers lightLayers;
			limen::stl::vector<Primitive> primitives;
			limen::stl::vector<Image> images;
			limen::stl::vector<Mesh> meshes, colliders;
			limen::stl::vector<Bvh> bvhs;
			limen::stl::map<limen::stl::string, Animation> animations; // by name
			limen::stl::vector<Skin> skins;
			limen::stl::vector<Player> players;
			limen::stl::vector<Node> nodes;
			Node root;
			// names its source left without the model's key (a game's material, texture and image paths, shared by what uses them): read as they are
			limen::stl::vector<limen::stl::string> shared;
			static const limen::property::Table& properties();

			// empty values left out; description paths are read relative to `root`; false: not an object
			ext::json::Value toJson() const;
			bool fromJson( const ext::json::Value&, const limen::stl::string& root = "" );
			// MAGIC, VERSION, properties, descriptions; false: not a manifest or another version, export it again
			limen::stl::vector<uint8_t> toBytes() const;
			bool fromBytes( const limen::stl::vector<uint8_t>& );
		};
		// a pack entry's bytes or a JSON file, description paths relative to `root`; false: missing or `refused`, an older form to export again
		bool LIMEN_API readManifest( const limen::stl::string& filename, Manifest&, const limen::stl::string& root = "", bool* refused = NULL );
	}
}
