#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>

#include <memory>
#include <optional>
#include <utility>

namespace uf {
	namespace graph {
		// what an export says of its graph (uf::graph::save): a folder's graph.json (JSON, edited by hand) or a pack's entry (bytes), one struct
		// (a string's default is "", a list's empty: what its JSON leaves out)
		struct UF_API Manifest {
			// a part of a file beside it (length 0: all of it)
			struct UF_API Range { uf::stl::string filename; size_t offset = 0, length = 0; static const uf::property::Table& properties(); };
			// names and their structs' file (materials, textures); a material's path where it is written apart, its surface ("" none), by place
			struct UF_API Table {
				uf::stl::vector<uf::stl::string> names;
				uf::stl::string buffer;
				size_t count = 0, length = 0;
				uf::stl::vector<uf::stl::string> paths, surfaces;
				static const uf::property::Table& properties();
			};
			struct UF_API Sampler { uf::stl::string min, mag, u, v, w; static const uf::property::Table& properties(); };
			struct UF_API Samplers { uf::stl::vector<uf::stl::string> names; uf::stl::vector<Sampler> descriptors; static const uf::property::Table& properties(); };
			// a file of its own
			struct UF_API Blob { uf::stl::string buffer; size_t length = 0; static const uf::property::Table& properties(); };
			// the lightmaps' layers (uf::lightmap::pack): each atlas's tiles, their pixels' lengths in `buffer` in order
			struct UF_API LightLayers {
				struct UF_API Layer { int32_t id = 0; size_t length = 0; static const uf::property::Table& properties(); };
				struct UF_API Tile { uint32_t x = 0, y = 0, w = 0, h = 0; size_t base = 0; uf::stl::vector<Layer> layers; static const uf::property::Table& properties(); };
				struct UF_API Atlas { uf::stl::string image; uf::stl::vector<Tile> tiles; static const uf::property::Table& properties(); };
				uf::stl::vector<Atlas> atlases;
				uf::stl::vector<std::pair<int32_t, float>> levels; // [ id, level ]
				bool presetStyles = false;
				uf::stl::string buffer;
				size_t length = 0;
				static const uf::property::Table& properties();
			};
			struct UF_API Primitive { uf::stl::string name; size_t count = 0, offset = 0, length = 0; static const uf::property::Table& properties(); };
			struct UF_API Image {
				struct UF_API Dtex : Range { uf::stl::string format; static const uf::property::Table& properties(); }; // (the Dreamcast's layout of it)
				uf::stl::string name;
				int32_t format = 0;
				uint32_t layers = 1;
				uf::stl::string key, filename; // key: a material's written apart (filename then its own)
				size_t offset = 0, length = 0;
				std::optional<Dtex> dtex;
				bool cube = false, lightmap = false;
				static const uf::property::Table& properties();
			};
			// a mesh as uf::Mesh has it: its inputs' attributes and its buffers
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
			// a mesh's strips: their index and draw-command inputs and buffers, read over its vertices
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
				bool posed = false; // (pod::Skin's)
				static const uf::property::Table& properties();
			};
			// a clip its importer plays on one skin (uf::graph::Model::players); `once`: held at its end, else it loops (not `loop`: the JSON form drops a false)
			struct UF_API Player {
				uf::stl::string name; // (its animation's, as `animations` has it)
				int32_t skin = -1;
				float speed = 1.0f;
				bool once = false;
				static const uf::property::Table& properties();
			};
			struct UF_API Node {
				int32_t index = -1, skin = -1, mesh = -1, parent = -1;
				uf::stl::vector<int32_t> children;
				std::shared_ptr<const uf::description::Description> description; // (not a property: the manifest reads and writes it)
				static const uf::property::Table& properties();
			};

			std::shared_ptr<const uf::description::Description> imported; // the import's description (not a property, as a node's)
			uf::stl::string key;
			Table materials, textures;
			Samplers samplers;
			Blob ambientProbes;
			LightLayers lightLayers;
			uf::stl::vector<Primitive> primitives;
			uf::stl::vector<Image> images;
			uf::stl::vector<Mesh> meshes, colliders;
			uf::stl::vector<Bvh> bvhs;
			uf::stl::map<uf::stl::string, Animation> animations; // (by name, without the graph's key)
			uf::stl::vector<Skin> skins;
			uf::stl::vector<Player> players;
			uf::stl::vector<Node> nodes;
			Node root;
			static const uf::property::Table& properties();

			// as JSON (what is "", empty or not there left out); read back with its descriptions' paths from `root` (false: not an object)
			ext::json::Value toJson() const;
			bool fromJson( const ext::json::Value&, const uf::stl::string& root = "" );
			// as bytes (MAGIC, VERSION, its properties, its descriptions'); false: not one, or of another version (said: export it again)
			uf::stl::vector<uint8_t> toBytes() const;
			bool fromBytes( const uf::stl::vector<uint8_t>& );
		};
		// an export's file read, whichever form it is in (a pack's entry: its bytes; else JSON, `root` what its descriptions' paths are from). False: not
		// there, or `refused` (said: of an older form, export it again)
		bool UF_API readManifest( const uf::stl::string& filename, Manifest&, const uf::stl::string& root = "", bool* refused = NULL );
	}
}
