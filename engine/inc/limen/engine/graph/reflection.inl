// reflection probes: a cube map at a place; a drawn object reflects the nearest where its draws have no cube map of their own
#include <limen/utils/memory/vector.h>

namespace pod {
	struct LIMEN_API ReflectionProbes {
		struct Probe {
			pod::Vector3f position = {};
			int32_t texture = -1; // its cube map's place among the registry's textures
			uint32_t owner = 0; // the graph token that gave it
		};
		limen::stl::vector<Probe> probes;
		uint32_t revision = 0; // changed as probes come and go: who took one takes it again
	};
}

namespace limen {
	namespace graph {
		namespace reflection {
			// as a model describes them, `reflection.probes`: its place and its cube map's texture key
			struct LIMEN_API Described {
				pod::Vector3f position = {};
				limen::stl::string texture;
				static const limen::property::Table& properties();
			};
			struct LIMEN_API Probes {
				limen::stl::vector<Described> probes;
				static const limen::property::Table& properties();
			};
			void LIMEN_API add( pod::ReflectionProbes& probes, const pod::Vector3f& position, int32_t texture, uint32_t owner = 0 );
			size_t LIMEN_API remove( pod::ReflectionProbes& probes, uint32_t owner );
			// the texture place of the probe nearest a point, -1: none
			int32_t LIMEN_API nearest( const pod::ReflectionProbes& probes, const pod::Vector3f& position );
		}
	}
}
