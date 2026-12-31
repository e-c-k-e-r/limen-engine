#pragma once

#include <limen/ext/vulkan/rendermode.h>
#include <chrono>

namespace ext {
	namespace vulkan {
		struct LIMEN_API DeferredRenderMode : public ext::vulkan::RenderMode {
			RenderTarget forwardRenderTarget;
			uint32_t portalViews = 0; // the views through portals its geometry is drawn for after its own (its view's, limen::renderer::ViewPortals)
			uint32_t portalGhosts = 0; // and what is halfway through one, drawn again where it comes out
			uint32_t portalGhostDrawables[8] = {}; // each one's drawable (limen::renderer::PortalGhost::drawable), the one drawn again for it
			// its post passes' own (two modes are alive while a scene's waits to be freed and the next scene's is created): the depth pyramid's counter, the bloom's and the DOF's mip views, the DOF's focus
			struct Postprocess {
				ext::vulkan::Buffer atomicCounter;
				limen::stl::vector<VkImageView> views;
				limen::stl::vector<VkImageView> viewsUp;
				ext::vulkan::Buffer focus; // the DOF's: the distance that is in focus
			};
			struct { Postprocess depthPyramid, bloom, dof; } postprocesses;
			ext::vulkan::Buffer exposure; // the adaptation's (display/exposure): the exposure now, what the frame measured (limen::renderer::ViewSettings' adaptation)
			// what its GI and path tracer keep from frame to frame, the frame's size (grown at a resize): the view's own, not its scene's
			struct { ext::vulkan::Buffer screen, history; } gi; // history: each pixel's lit colour and depth, the last two frames, that reflections read
			struct { ext::vulkan::Buffer history, temporal, filter, aux, sparse, specular; } pt;
			ext::vulkan::Texture2D depthPyramid; // (the culling reads it, and an upscaler)
			uint32_t scene = 0; // the renderer scene it draws (limen::renderer::SceneId: views.cpp's setScene)
			limen::stl::vector<uint64_t> bound; // that scene's arrays as its passes were bound to them (one reallocated bigger is bound again)
			
			virtual const limen::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual RenderTarget& getRenderTarget(size_t = 0);
			virtual void createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual bool recordsBySlot() const;
			virtual void initialize( Device& device );
			virtual void build( bool = true );
			virtual void tick();
			virtual void render();
			virtual void destroy();

			// GI pipelines compile on workers and are swapped in when done
			bool giPending = false, giReady = false, giFailed = false;
			bool bakeRecorded = false; // (its frames have a bake's tile: ext::vulkan::bakeShading)
			size_t giTasks = 0;
			std::chrono::steady_clock::time_point giStarted;
			void giStart( const GraphicDescriptor& shading, const GraphicDescriptor& passes );
			void giDone( bool succeeded );

			// a compute shader over the frame, after its stage: `engine.ext.vulkan.post` and the scene's `post` (by name, a scene's changes the renderer's)
			// what it reads and writes is by the names of its variables: an image is the attachment (imageColor, samplerId: `color`, `id`), a buffer the graph's (instances, objects, ...), a uniform's members are its `params`
			struct Post {
				limen::stl::string name = "";
				limen::stl::string shader = "";
				limen::stl::string stage = "final"; // "lit": the shaded frame before the bloom, "final": after the bloom and the dof, before the tonemap
				bool enabled = true;
				bool usable = false; // its shader is in and all it reads is there
				limen::renderer::PostParams params;
				uint8_t writes = 0; // frames whose uniforms are still to be written
			};
			limen::stl::vector<Post> posts;
			limen::stl::vector<limen::renderer::Post> viewPosts; // its scene's, over the renderer's
			Post* post( const limen::stl::string& name );
			void postEnable( const limen::stl::string& name, bool );
			void postSet( const limen::stl::string& name, const limen::stl::string& key, const limen::stl::vector<double>& );
		};
	}
}