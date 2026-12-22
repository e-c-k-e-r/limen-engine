#pragma once

#include <limen/ext/opengl/device.h>
#include <limen/ext/opengl/commands.h>
#include <limen/ext/opengl/graphic.h>
#include <limen/utils/mesh/mesh.h>

namespace ext {
	namespace opengl {		
		struct LIMEN_API RenderMode : public Buffers {
			bool execute = false;
			bool executed = false;
			bool rebuild = false;
			bool rerecord = false;
			bool resized = false;
			
			uint32_t width = 0;
			uint32_t height = 0;
			float scale = 0;

			ext::opengl::Graphic blitter;
			limen::stl::vector<CommandBuffer::InfoVariant::function_t> overlays; // run after its graphics, each frame: what they draw then (the immediate Gui's)
			limen::stl::vector<CommandBuffer::InfoVariant::function_t> underlays; // run before them, after the clear (the sky's)

			struct {
				limen::stl::string name = "";
				limen::stl::string type = "";
				limen::stl::string target = "";
				limen::stl::string pipeline = "";
				limen::stl::vector<limen::stl::string> pipelines;
			//	limen::stl::vector<uint8_t> outputs;
				
				limen::stl::unordered_map<limen::stl::string, uint8_t> attachments;
				limen::stl::unordered_map<limen::stl::string, uint8_t> buffers;

				struct {
					float frequency = 0.0f;
					float timer = 0.0f;
					bool execute = true;
				} limiter;

				uint8_t subpasses = 1;
				uint8_t samples = 1;
				uint8_t eyes = 1;
				uint8_t views = 1;
				bool compute = false;

			} metadata;
			
			Device* device = GL_NULL_HANDLE;
			RenderTarget renderTarget;

			GLhandle(VkSemaphore) renderCompleteSemaphore;
			limen::stl::vector<GLhandle(VkFence)> fences;
			
			limen::thread::id_t mostRecentCommandPoolId;
			limen::ThreadUnique<CommandBuffer> commands;

			virtual ~RenderMode();

			ext::opengl::Graphic& getBlitter();
			virtual RenderTarget& getRenderTarget(size_t = 0);

			bool hasAttachment( const limen::stl::string& ) const;
			const RenderTarget::Attachment& getAttachment( const limen::stl::string& ) const;
			size_t getAttachmentIndex( const limen::stl::string& ) const;

			bool hasBuffer( const limen::stl::string& ) const;
			const Buffer& getBuffer( const limen::stl::string& ) const;
			size_t getBufferIndex( const limen::stl::string& ) const;

			const limen::stl::string getTarget() const;
			void setTarget( const limen::stl::string& );

			virtual const limen::stl::string getName() const;
			virtual const limen::stl::string getType() const;

			virtual CommandBuffer& getCommands( limen::thread::id_t = limen::thread::current_id() );

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			virtual void bindGraphicPushConstants( ext::opengl::Graphic*, size_t = 0 );
			
			virtual void initialize( Device& device );
			virtual void createCommandBuffers();
			virtual void createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void bindPipelines();
			virtual void bindPipelines( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void tick();
			virtual void render();
			virtual void destroy();
			virtual void synchronize( uint64_t = UINT64_MAX );
			virtual void pipelineBarrier( GLhandle(VkCommandBuffer), uint8_t = -1 );
		};
	}
}