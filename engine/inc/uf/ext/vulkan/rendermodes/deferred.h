#pragma once

#include <uf/ext/vulkan/rendermode.h>
#include <chrono>

namespace ext {
	namespace vulkan {
		struct UF_API DeferredRenderMode : public ext::vulkan::RenderMode {
			RenderTarget forwardRenderTarget;
			// its post passes' own (two modes are alive while a scene's waits to be freed and the next scene's is made): the depth pyramid's counter, the bloom's and the DOF's mip views, the DOF's focus
			struct Postprocess {
				ext::vulkan::Buffer atomicCounter;
				uf::stl::vector<VkImageView> views;
				uf::stl::vector<VkImageView> viewsUp;
				ext::vulkan::Buffer focus; // the DOF's: the distance that is in focus
			};
			struct { Postprocess depthPyramid, bloom, dof; } postprocesses;
			// what its GI and path tracer keep from frame to frame, the frame's size (made bigger at a resize): the view's own, not its scene's
			struct { ext::vulkan::Buffer screen; } gi;
			struct { ext::vulkan::Buffer history, temporal, filter, aux, sparse, specular; } pt;
			ext::vulkan::Texture2D depthPyramid; // (the culling reads it, and an upscaler)
			uint32_t scene = 0; // the renderer scene it draws (uf::renderer::SceneId: views.cpp's setScene)
			uf::stl::vector<uint64_t> bound; // that scene's arrays as its passes were bound to them (one made again, bigger, is bound again)
			
			virtual const uf::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual RenderTarget& getRenderTarget(size_t = 0);
			virtual void createCommandBuffers( const uf::stl::vector<ext::vulkan::Graphic*>& graphics );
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
				uf::stl::string name = "";
				uf::stl::string shader = "";
				uf::stl::string stage = "final"; // "lit": the shaded frame before the bloom, "final": after the bloom and the dof, before the tonemap
				bool enabled = true;
				bool usable = false; // its shader is in and all it reads is there
				uf::renderer::PostParams params;
				uint8_t writes = 0; // frames whose uniforms are still to be written
			};
			uf::stl::vector<Post> posts;
			uf::stl::vector<uf::renderer::Post> viewPosts; // its scene's, over the renderer's
			Post* post( const uf::stl::string& name );
			void postEnable( const uf::stl::string& name, bool );
			void postSet( const uf::stl::string& name, const uf::stl::string& key, const uf::stl::vector<double>& );
		};
	}
}