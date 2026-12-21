// light styles / animated lights: a face keeps each light on its own, the atlas has their sum
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

namespace pod {
	struct UF_API LightmapTile {
		struct Layer {
			int32_t id = 0;
			uf::stl::vector<uint8_t> pixels;
		};
		pod::Vector2ui coord = {};
		pod::Vector2ui size = {};
		uf::stl::vector<uint8_t> base;
		uf::stl::vector<Layer> layers;
	};

	struct UF_API LightLayers {
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::LightmapTile>> atlases; // by the key of the atlas's image
		uf::stl::unordered_map<int32_t, float> levels;
		uf::stl::unordered_set<int32_t> changed;
		bool presetStyles = false;

		// pixel bytes
		size_t bytes() const {
			size_t total = 0;
			for ( auto& pair : atlases ) for ( auto& tile : pair.second ) {
				total += tile.base.size();
				for ( auto& layer : tile.layers ) total += layer.pixels.size();
			}
			return total;
		}
		bool empty() const { return atlases.empty(); }
	};
}
