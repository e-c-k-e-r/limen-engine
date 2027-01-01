// ambient probes: a colour per cube face, +x -x +y -y +z -z
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/vector.h>

namespace pod {
	struct LIMEN_API AmbientProbes {
		struct Probe {
			pod::Vector3f position = {};
			pod::Vector3f cube[6] = {};
		};
		limen::stl::vector<Probe> probes;
		limen::stl::vector<uint32_t> owners;
		float cell = 4.0f;
		limen::stl::unordered_map<uint64_t, limen::stl::vector<uint32_t>> grid;
		uint32_t revision = 0; // one more each time probes are added or taken away (what takes its light from them takes it again)
	};
}

namespace limen {
	namespace graph {
		namespace ambient {
			void LIMEN_API add( pod::AmbientProbes& probes, const pod::Vector3f& position, const pod::Vector3f* cube, uint32_t owner = 0 );
			bool LIMEN_API empty( const pod::AmbientProbes& probes );
			void LIMEN_API clear( pod::AmbientProbes& probes );
			uint32_t LIMEN_API ownerOf( const pod::AmbientProbes& probes, size_t index );
			size_t LIMEN_API count( const pod::AmbientProbes& probes, uint32_t owner );
			size_t LIMEN_API remove( pod::AmbientProbes& probes, uint32_t owner );
			// ambient light about a place: probes within `radius`, nearer count more; false if none
			bool LIMEN_API sample( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f* cube, float radius = 4.0f );
			uint64_t LIMEN_API key( const pod::AmbientProbes& probes, const pod::Vector3f& position );
			int64_t LIMEN_API cellOf( const pod::AmbientProbes& probes, float v );
			uint64_t LIMEN_API keyOf( int64_t x, int64_t y, int64_t z );
		}
	}
}
