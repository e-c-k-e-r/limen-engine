#pragma once

namespace pod {
	struct CachedCamera {
		pod::Camera camera;
		size_t lastFrame = 0;
	};
}

namespace uf {
	namespace SceneBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string name; // what it was loaded as (`game:Scene.Load`'s), not its entity's name
			uf::stl::string map; // and the map it was given, "" for none
			struct {
				size_t hash;
				// a scene of one file (scenes/<name>.pack): it, and the mounts of its roots over data/ (for as long as the scene is)
				uf::stl::string pack;
				uf::stl::string folder; // where its own files are known: the scene's folder they were exported from, so they keep their IDs
				uf::stl::vector<size_t> packed;
			} mount;
		);
	}
}