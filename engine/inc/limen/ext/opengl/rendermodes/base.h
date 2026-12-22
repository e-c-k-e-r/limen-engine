#pragma once

#include <limen/ext/opengl/rendermode.h>

namespace ext {
	namespace opengl {
		struct LIMEN_API BaseRenderMode : public RenderMode {
			virtual const limen::stl::string getType() const;
			
			virtual void initialize( Device& device );
			virtual void createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void tick();
			virtual void render();
			virtual void destroy();
		};
	}
}