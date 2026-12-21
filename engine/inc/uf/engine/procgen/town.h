#pragma once

// plan of a generated town: plots that wave function collapse (wfc.h) makes fit, roads joined through a centre
// `kind` is the tile name without its turn, `rotation` is quarter turns about y (+x to +z); houses face +z, roads go along x

#include <uf/config.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/string.h>

#include <cstdint>

namespace uf {
	namespace procgen {
		struct UF_API TownSettings {
			uint64_t seed = 1;
			int32_t width = 20, depth = 20; // plots
			uint32_t tries = 48;
			uint32_t houses = 0;
		};
		struct UF_API Plot {
			uf::stl::string kind;
			uint8_t rotation = 0;
			bool road() const { return kind.compare( 0, 5, "road_" ) == 0 || kind == "road"; }
		};
		struct UF_API Town {
			TownSettings settings;
			uint64_t seed = 0;
			uint32_t tried = 0;
			int32_t width = 0, depth = 0;
			uf::stl::vector<Plot> plots; // by z, then x
			const Plot& at( int32_t x, int32_t z ) const { return plots[size_t( z ) * width + x]; }
			size_t count( const uf::stl::string& kind ) const;
		};
		// false if no seed gave a plan with joined roads and enough houses
		bool UF_API generate( const TownSettings& settings, Town& out );
	}
}
