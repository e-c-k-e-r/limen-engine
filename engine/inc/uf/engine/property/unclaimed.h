#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>

namespace uf { class Entity; }

namespace uf {
	namespace property {
		// what of a scene's entities is unclaimed (what their descriptions said as they were built since the last scene started, uf::description::unclaimed):
		// each key, one that says it
		struct Unclaimed {
			struct Seen { size_t count = 0; uf::stl::string example; };
			uf::stl::string scene; // its name (what it was loaded as)
			size_t entities = 0, saying = 0; // (saying: keys said, each by one description)
			uf::stl::map<uf::stl::string, Seen> keys;
		};
		Unclaimed UF_API unclaimedIn( uf::Entity& scene );
		// what of a scene's entities is unclaimed, kept as it starts (dev builds), and said when engine.debug.properties.unclaimed says; the JSON made as it
		// loaded (since uf::property::loading), said when engine.debug.properties.json says (any build)
		void UF_API reportUnclaimed( uf::Entity& scene );
		// a scene begins loading (uf::scene::loadScene)
		void UF_API loading();
		// what was kept of each scene that started, in order (none but in dev builds)
		const uf::stl::vector<Unclaimed>& UF_API unclaimedOfScenes();
	}
}
