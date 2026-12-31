#pragma once

#include <limen/utils/mesh/mesh.h>
#include <limen/utils/image/image.h>
#include <limen/utils/camera/camera.h>
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/buffer.h>
#include <limen/ext/vulkan/texture.h>
#include <limen/ext/vulkan/graphic.h>

#include <atomic>

#define VK_COMMAND_BUFFER_CALLBACK( pass, commandBuffer, i, f ) {\
	auto it = commandBufferCallbacks.find(pass);\
	if ( it != commandBufferCallbacks.end() ) {\
		commandBufferCallbacks[pass]( commandBuffer, i );\
		f;\
	}\
}

namespace ext {
	namespace vulkan {
		struct Graphic;

		// bumped when a RenderMode is created, copied or destroyed; the cached list is good until then
		extern LIMEN_API std::atomic<size_t> renderModeRevision;
		
		struct LIMEN_API RenderMode : public Buffers {
			struct Lifecycle {
				Lifecycle() { ++renderModeRevision; }
				Lifecycle( const Lifecycle& ) { ++renderModeRevision; }
				Lifecycle& operator=( const Lifecycle& ) { return *this; }
				~Lifecycle() { ++renderModeRevision; }
			} lifecycle;

			bool execute = false;
			bool executed = false;
			bool rebuild = false;
			bool rerecord = false;
			// its commands to record again slot by slot (a bit each: swapchain's): each as its turn comes, after its slot's fence is waited, so a
			// record again waits for nothing (recordsBySlot: one that can; else all at once, after the GPU is done with them)
			uint32_t stale = 0;
			int32_t onlySlot = -1; // (recording that slot alone, into the commands it has)
			bool resized = false;
			
			uint32_t width = 0;
			uint32_t height = 0;
			float scale = 0;

			ext::vulkan::Graphic blitter;
			limen::stl::vector<ext::vulkan::Graphic*> overlays; // its own, drawn after the scene's (the immediate Gui)

			struct {
				// over what its draws are recorded with (the baker's, a shadow map's bias)
				struct {
					int16_t cull = -1; // a CullMode; -1: the draw's
					bool conservative = false;
					struct { bool enabled = false; float constant = 0, slope = 0, clamp = 0; } bias;
				} descriptor;
				bool vr = false; // the immediate gui drawn for VR
				bool offscreen = false; // drawn into a texture (a view's feed): its blitter is not drawn to the swapchain, its draws' eyes are its own `camera` buffer's

				limen::stl::string name = "";
				limen::stl::string type = "";
				limen::stl::string target = "";
				limen::stl::string pipeline = "";
				limen::stl::vector<limen::stl::string> pipelines;
				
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

				pod::Camera camera;
			} metadata;
			
			Device* device = VK_NULL_HANDLE;
			RenderTarget renderTarget;

			limen::stl::vector<VkSemaphore> renderCompleteSemaphores;
			limen::stl::vector<VkFence> fences;
			Device::UploadsSubmit uploads; // what queue()'s submit waits on, until it is submitted
			VkQueryPool gpuQueryPool = VK_NULL_HANDLE;
			uint32_t gpuQueryPending = 0;
			uint8_t gpuMarkCount[16] = {};
			const char* gpuMarkLabels[16][16] = {};
			ext::vulkan::QueueEnum queueEnum = {};
			
			typedef limen::stl::vector<VkCommandBuffer> commands_container_t;
			limen::thread::id_t mostRecentCommandPoolId;
			limen::ThreadUnique<commands_container_t> commands;

			constexpr static int32_t CALLBACK_BEGIN = -1;
			constexpr static int32_t CALLBACK_END = -2;
			constexpr static int32_t EXECUTE_BEGIN = -3;
			constexpr static int32_t EXECUTE_END = -4;
			
			typedef std::function<void(VkCommandBuffer, size_t)> callback_t;
			limen::stl::unordered_map<int32_t, callback_t> commandBufferCallbacks;
			
			void bindCallback( int32_t, const callback_t& );
			
			pod::Image screenshot(size_t = 0, size_t = 0);

			commands_container_t& getCommands( limen::thread::id_t = limen::thread::current_id() );
			void lockMutex( limen::thread::id_t = limen::thread::current_id() );
			bool tryMutex( limen::thread::id_t = limen::thread::current_id() );
			void unlockMutex( limen::thread::id_t = limen::thread::current_id() );
			std::lock_guard<std::mutex> guardMutex( limen::thread::id_t = limen::thread::current_id() );
			
			void cleanupAllCommands();
			void cleanupCommands( limen::thread::id_t = limen::thread::current_id() );
			
			ext::vulkan::Graphic& getBlitter();
			virtual RenderTarget& getRenderTarget(size_t = 0);

			bool hasAttachment( const limen::stl::string& ) const;
			const RenderTarget::Attachment& getAttachment( const limen::stl::string& ) const;
			size_t getAttachmentIndex( const limen::stl::string& ) const;

			bool hasBuffer( const limen::stl::string& ) const;
			const Buffer& getBuffer( const limen::stl::string& ) const;
			size_t getBufferIndex( const limen::stl::string& ) const;

			const limen::stl::string getTarget() const;
			void setTarget( const limen::stl::string& );

			// begin/end timestamps per frame, read back as gpu: <name> while profiling
			void gpuTimestamp( VkCommandBuffer, size_t frame, bool begin );
			// timestamp mid frame, reported as `gpu: <name>: <label>`; label kept by pointer so a literal or interned, 14 per render mode
			void gpuMark( VkCommandBuffer, size_t frame, const char* label );
			void gpuCollect( size_t frame );

			virtual ~RenderMode();
			// RAII
			virtual const limen::stl::string getName() const;
			// name for logs and profiling, or the type when empty (the default is named "" on purpose)
			const limen::stl::string getDisplayName() const;
			virtual const limen::stl::string getType() const;
			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual void initialize( Device& device );
			virtual void createCommandBuffers();
			virtual bool recordsBySlot() const { return false; }
			void recordSlot( size_t slot );
			virtual void createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual void bindPipelines();
			virtual void bindPipelines( const limen::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual void build( bool = true );
			virtual void tick();
			virtual void render();
			virtual void destroy();
			virtual void synchronize( uint64_t = UINT64_MAX );
			virtual void pipelineBarrier( VkCommandBuffer, uint8_t = -1 );

			virtual VkSubmitInfo queue();
		};
	}
}