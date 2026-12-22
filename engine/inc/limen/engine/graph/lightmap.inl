// light styles / animated lights: a face keeps each light on its own, the atlas has their sum
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/vector.h>

namespace pod {
	struct LIMEN_API LightmapTile {
		struct Layer {
			int32_t id = 0;
			limen::stl::vector<uint8_t> pixels;
		};
		pod::Vector2ui coord = {};
		pod::Vector2ui size = {};
		limen::stl::vector<uint8_t> base;
		limen::stl::vector<Layer> layers;
	};

	struct LIMEN_API LightLayers {
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<pod::LightmapTile>> atlases; // by the key of the atlas's image
		limen::stl::unordered_map<int32_t, float> levels;
		limen::stl::unordered_set<int32_t> changed;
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
