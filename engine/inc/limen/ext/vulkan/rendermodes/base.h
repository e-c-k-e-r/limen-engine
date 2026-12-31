#pragma once

#include <limen/ext/vulkan/rendermode.h>

namespace ext {
	namespace vulkan {
		struct LIMEN_API BaseRenderMode : public RenderMode {	
			virtual const limen::stl::string getType() const;
			
			virtual void initialize( Device& device );
			virtual void createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			virtual void build( bool = true );
			virtual void tick();
			virtual VkSubmitInfo queue();
			virtual void render();
			virtual void destroy();
			virtual bool recordsBySlot() const;

			bool _acquire(); // false: no image (the swapchain is made again first), no frame
			void _record();
		};
	}
}