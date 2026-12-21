#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>

namespace uf { class Entity; }

namespace uf {
	namespace property {
		// description keys nothing claimed in the descriptions read since the last scene started, see uf::description::unclaimed; a file that has each
		struct Unclaimed {
			uf::stl::string scene; // the name it was loaded as
			uf::stl::map<uf::stl::string, uf::stl::string> keys;
		};
		Unclaimed UF_API unclaimedIn( uf::Entity& scene );
		// records a starting scene's unclaimed keys in dev builds, logged with engine.debug.properties.unclaimed;
		// engine.debug.properties.json logs the JSON built since uf::property::loading, any build
		void UF_API reportUnclaimed( uf::Entity& scene );
		// a scene begins loading, from uf::scene::loadScene
		void UF_API loading();
		// each started scene's report, in order; empty outside dev builds
		const uf::stl::vector<Unclaimed>& UF_API unclaimedOfScenes();
	}
}
