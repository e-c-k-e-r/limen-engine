#pragma once

#include <uf/utils/renderer/backend.h>

namespace pod {
	// the renderer's view of a scene, uf::renderer::createView: a scene component created by its Init3D, released when it unloads
	struct UF_API SceneView {
		uf::renderer::ViewId id = 0;
		uf::renderer::TextureId sky = 0; // its sky box cube, the scene destroys it
		bool lost = false; // it had a view at a renderer restart: recreated with the next
	};
}
