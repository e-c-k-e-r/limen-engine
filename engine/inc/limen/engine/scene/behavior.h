#pragma once

namespace pod {
	struct CachedCamera {
		pod::Camera camera;
		size_t lastFrame = 0;
	};
}

namespace limen {
	namespace SceneBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		LIMEN_BEHAVIOR_DEFINE_TRAITS();
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string name; // what it was loaded as (`game:Scene.Load`'s), not its entity's name
			limen::stl::string map; // and the map it was given, "" for none
			struct {
				size_t hash;
				// a scene of one file (scenes/<name>.pack): it, and the mounts of its roots over data/ (for as long as the scene is)
				limen::stl::string pack;
				limen::stl::string folder; // where its own files are known: the scene's folder they were exported from, so they keep their IDs
				limen::stl::vector<size_t> packed;
			} mount;
		);
	}
}