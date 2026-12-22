#pragma once

#include <limen/ext/opengl/rendermode.h>
#include <limen/ext/opengl/graphic.h>

namespace ext {
	namespace opengl {
		struct LIMEN_API RenderTargetRenderMode : public RenderMode {
			virtual const limen::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual void createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void initialize( Device& device );
			virtual void tick();
			virtual void destroy();
			virtual void render();
			virtual void pipelineBarrier( GLhandle(VkCommandBuffer), uint8_t = -1 );
		};
	}
}