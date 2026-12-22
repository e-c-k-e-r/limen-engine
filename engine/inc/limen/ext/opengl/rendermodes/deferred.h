#pragma once

#include <limen/ext/opengl/rendermode.h>
#include <limen/ext/opengl/graphic.h>

namespace ext {
	namespace opengl {
		struct LIMEN_API DeferredRenderMode : public RenderMode {
			// its view's fog by distance (setSettings: from, to, the most of it; its colour), what its world is seen through and its sky is not
			struct { pod::Vector3f distance = {}; pod::Vector3f color = {}; } fog;

			// RAII
			virtual const limen::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );

			virtual void createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void initialize( Device& device );
			virtual void tick();
			virtual void render();
			virtual void destroy();
		};
	}
}