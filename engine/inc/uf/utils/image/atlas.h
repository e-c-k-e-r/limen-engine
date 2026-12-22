#pragma once

#include <uf/utils/image/image.h>
#include <uf/utils/memory/unordered_map.h>

namespace pod {
	struct UF_API Atlas {
		typedef uf::stl::string hash_t;
		struct Tile {
			pod::Image image;
			pod::Vector2ui size = {};
			pod::Vector2ui coord = {};
		};
		typedef uf::stl::vector<pod::Image> images_t;
		typedef uf::stl::unordered_map<hash_t, Tile> atlas_t;

		pod::Image image;
		pod::Atlas::atlas_t tiles;
	};
}

namespace uf {
	namespace atlas {
		pod::Atlas::hash_t UF_API add( pod::Atlas& atlas, const pod::Image& image, const pod::Atlas::hash_t& hash );
		pod::Atlas::hash_t UF_API add( pod::Atlas& atlas, const pod::Image& image );

		void UF_API generate( pod::Atlas& atlas, size_t padding = 1 ); // a texel's gutter of each image's edge, so sampling one doesn't reach its neighbour
		void UF_API generate( pod::Atlas& atlas, const uf::stl::vector<pod::Image>& images, size_t padding = 1 );
		void UF_API clear( pod::Atlas& atlas, bool full = true );
		bool UF_API has( const pod::Atlas& atlas, const pod::Atlas::hash_t& hash );

		pod::Vector2f UF_API mapUv( const pod::Atlas& atlas, const pod::Vector2f& uv, const pod::Atlas::hash_t& hash );
		pod::Image& UF_API get( pod::Atlas& atlas );
		const pod::Image& UF_API get( const pod::Atlas& atlas );
	}
}
