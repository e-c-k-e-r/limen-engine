#pragma once

#include <limen/utils/renderer/backend.h>

namespace pod {
	// the renderer's view of a scene, limen::renderer::createView: a scene component created by its Init3D, released when it unloads
	struct LIMEN_API SceneView {
		limen::renderer::ViewId id = 0;
		limen::renderer::TextureId sky = 0; // its sky box cube, the scene destroys it
		bool lost = false; // it had a view at a renderer restart: recreated with the next
	};
}
