#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/map.h>

namespace limen { class Entity; }

namespace limen {
	namespace property {
		// description keys nothing claimed in the descriptions read since the last scene started, see limen::description::unclaimed; a file that has each
		struct Unclaimed {
			limen::stl::string scene; // the name it was loaded as
			limen::stl::map<limen::stl::string, limen::stl::string> keys;
		};
		Unclaimed LIMEN_API unclaimedIn( limen::Entity& scene );
		// records a starting scene's unclaimed keys in dev builds, logged with engine.debug.properties.unclaimed;
		// engine.debug.properties.json logs the JSON built since limen::property::loading, any build
		void LIMEN_API reportUnclaimed( limen::Entity& scene );
		// a scene begins loading, from limen::scene::load
		void LIMEN_API loading();
		// each started scene's report, in order; empty outside dev builds
		const limen::stl::vector<Unclaimed>& LIMEN_API unclaimedOfScenes();
	}
}
