#pragma once

#include <limen/utils/image/image.h>
#include <limen/utils/memory/unordered_map.h>

namespace pod {
	struct LIMEN_API Atlas {
		typedef limen::stl::string hash_t;
		struct Tile {
			pod::Image image;
			pod::Vector2ui size = {};
			pod::Vector2ui coord = {};
		};
		typedef limen::stl::vector<pod::Image> images_t;
		typedef limen::stl::unordered_map<hash_t, Tile> atlas_t;

		pod::Image image;
		pod::Atlas::atlas_t tiles;
	};
}

namespace limen {
	namespace atlas {
		pod::Atlas::hash_t LIMEN_API add( pod::Atlas& atlas, const pod::Image& image, const pod::Atlas::hash_t& hash );
		pod::Atlas::hash_t LIMEN_API add( pod::Atlas& atlas, const pod::Image& image );

		void LIMEN_API generate( pod::Atlas& atlas, size_t padding = 1 ); // a texel's gutter of each image's edge, so sampling one doesn't reach its neighbour
		void LIMEN_API generate( pod::Atlas& atlas, const limen::stl::vector<pod::Image>& images, size_t padding = 1 );
		void LIMEN_API clear( pod::Atlas& atlas, bool full = true );
		bool LIMEN_API has( const pod::Atlas& atlas, const pod::Atlas::hash_t& hash );

		pod::Vector2f LIMEN_API mapUv( const pod::Atlas& atlas, const pod::Vector2f& uv, const pod::Atlas::hash_t& hash );
		pod::Image& LIMEN_API get( pod::Atlas& atlas );
		const pod::Image& LIMEN_API get( const pod::Atlas& atlas );
	}
}
