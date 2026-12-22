#pragma once

#include <limen/ext/vulkan/rendermode.h>

namespace ext {
	namespace vulkan {
		struct LIMEN_API RenderTargetRenderMode : public ext::vulkan::RenderMode {
			virtual const limen::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual void createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual void initialize( Device& device );
			virtual void build( bool = true );
			virtual void tick();
			virtual void destroy();
			virtual void render();
		};
	}
}