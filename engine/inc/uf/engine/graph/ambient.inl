// ambient probes: a colour per cube face, +x -x +y -y +z -z
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

namespace pod {
	struct UF_API AmbientProbes {
		struct Probe {
			pod::Vector3f position = {};
			pod::Vector3f cube[6] = {};
		};
		uf::stl::vector<Probe> probes;
		uf::stl::vector<uint32_t> owners;
		float cell = 4.0f;
		uf::stl::unordered_map<uint64_t, uf::stl::vector<uint32_t>> grid;
	};
}

namespace uf {
	namespace graph {
		namespace ambient {
			void UF_API add( pod::AmbientProbes& probes, const pod::Vector3f& position, const pod::Vector3f* cube, uint32_t owner = 0 );
			bool UF_API empty( const pod::AmbientProbes& probes );
			void UF_API clear( pod::AmbientProbes& probes );
			uint32_t UF_API ownerOf( const pod::AmbientProbes& probes, size_t index );
			size_t UF_API count( const pod::AmbientProbes& probes, uint32_t owner );
			size_t UF_API remove( pod::AmbientProbes& probes, uint32_t owner );
			// ambient light about a place: probes within `radius`, nearer count more; false if none
			bool UF_API sample( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f* cube, float radius = 4.0f );
			uint64_t UF_API key( const pod::AmbientProbes& probes, const pod::Vector3f& position );
			int64_t UF_API cellOf( const pod::AmbientProbes& probes, float v );
			uint64_t UF_API keyOf( int64_t x, int64_t y, int64_t z );
		}
	}
}
