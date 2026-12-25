#pragma once

#include <limen/ext/vulkan/vk.h>
#include <atomic>
#include <limen/ext/vulkan/buffer.h>
#include <limen/utils/window/window.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/thread/perthread.h>
#include <limen/utils/memory/stack.h>
#include <limen/utils/debug/checkpoint.h>

namespace ext {
	namespace vulkan {
		// vulkan:Instance.ExtensionsEnabled, vulkan:Device.ExtensionsEnabled, vulkan:Device.FeaturesEnabled: what was enabled, by name
		struct LIMEN_API Enabled {
			limen::stl::vector<limen::stl::string> names;
			static const limen::property::Table& properties();
		};
		enum QueueEnum {
			GRAPHICS,
			PRESENT,
			COMPUTE,
			TRANSFER,
			ACQUIRE,
		};
		struct CommandBuffer {
			bool immediate{true};
			QueueEnum queueType{QueueEnum::TRANSFER};
			VkCommandBuffer handle{VK_NULL_HANDLE};
			VkFence fence{VK_NULL_HANDLE};
			limen::thread::id_t threadId{limen::thread::current_id()};
			bool afterUploads{false};
			bool afterFrames{false}; // (a copy over what frames read: it waits for the frames submitted before it, see Device::frames)
			
			pod::Checkpoint* checkpoint = NULL;

			operator VkCommandBuffer() { return handle; }
		};

		struct DescriptorAllocator {
			VkDevice device = VK_NULL_HANDLE;
			VkDescriptorPool currentPool = VK_NULL_HANDLE;
			limen::stl::vector<VkDescriptorPool> usedPools;

			limen::stl::vector<VkDescriptorPoolSize> poolSizes = {
				{ VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
				{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4000 },
				{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4000 },
				{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
				{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2000 },
				{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
				{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2000 },
				{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
				{ VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 500 },
				{ VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 100 }
			};

			// most of each type the layouts hold, a pool is created with room for several sets
			limen::stl::unordered_map<VkDescriptorType, uint32_t> perSet;
			static constexpr uint32_t SETS_PER_POOL_OF_LARGEST = 8;

			void initialize( VkDevice );
			void destroy();
			void reserve( const VkDescriptorSetLayoutBinding* bindings, size_t count );
			VkDescriptorPool createPool();
			bool allocate( VkDescriptorSet* set, VkDescriptorSetLayout layout, uint32_t variableCount = 0 );
		};

		// one layout per distinct descriptor set, shared by pipelines that say the same
		struct DescriptorLayoutCache {
			limen::stl::unordered_map<limen::stl::string, VkDescriptorSetLayout> layouts;
			VkDevice device = VK_NULL_HANDLE;
			// the layout of these bindings (and their flags, one each), created if missing
			VkDescriptorSetLayout get( DescriptorAllocator& allocator, const limen::stl::vector<VkDescriptorSetLayoutBinding>& bindings, const limen::stl::vector<VkDescriptorBindingFlags>& flags, bool updateAfterBind );
			void destroy();
			size_t size() const { return layouts.size(); }
		};

		struct Texture;

		struct LIMEN_API Device {
			VkInstance instance;
			VkDebugUtilsMessengerEXT debugMessenger;
			VkSurfaceKHR surface;
			bool surfaceless = false;
			VkPhysicalDevice physicalDevice;
			VkDevice logicalDevice;
			struct {
				limen::ThreadUnique<VkCommandPool> graphics;
				limen::ThreadUnique<VkCommandPool> compute;
				limen::ThreadUnique<VkCommandPool> transfer;
			} commandPool;

			VkPhysicalDeviceProperties properties;
			VkPhysicalDeviceFeatures features;
			VkPhysicalDeviceFeatures enabledFeatures;
			VkPhysicalDeviceMemoryProperties memoryProperties;
			
			VkPhysicalDeviceProperties2 properties2;
			VkPhysicalDeviceFeatures2 features2;
			VkPhysicalDeviceFeatures2 enabledFeatures2;
			VkPhysicalDeviceMemoryProperties2 memoryProperties2;
			uint32_t descriptorArrayLimit = 0;

			struct {
				struct {
					limen::stl::vector<VkExtensionProperties> instance;
					limen::stl::vector<VkExtensionProperties> device;
				} properties;
				struct {
					limen::stl::vector<limen::stl::string> instance;
					limen::stl::vector<limen::stl::string> device;
				} supported;
				struct {
					limen::stl::unordered_map<limen::stl::string, bool> instance;
					limen::stl::unordered_map<limen::stl::string, bool> device;
				} enabled;
			} extensions;
			
			VkPipelineCache pipelineCache;
			size_t pipelineCacheSaved = 0;
			void savePipelineCache();
			void savePipelineCacheAsync();
			DescriptorAllocator descriptorAllocator;
			DescriptorLayoutCache descriptorLayouts;

			limen::stl::vector<VkQueueFamilyProperties> queueFamilyProperties;
			
			struct {
				limen::ThreadUnique<VkQueue> graphics;
				limen::ThreadUnique<VkQueue> present;
				limen::ThreadUnique<VkQueue> compute;
				limen::ThreadUnique<VkQueue> transfer;
				limen::ThreadUnique<VkQueue> acquire;
			} queues;
			
			struct {
				struct CommandBuffer {
					limen::stl::vector<VkCommandBuffer> commandBuffers;
					limen::stl::vector<VkFence> fences;
				};

				limen::stl::unordered_map<QueueEnum, limen::stl::unordered_map<limen::thread::id_t, CommandBuffer>> commandBuffers;
				
				limen::stl::vector<Buffer> buffers;
				limen::stl::vector<AccelerationStructure> ass;
				limen::stl::vector<Texture> textures;
			} transient;

			struct Retired {
				VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
				Buffer buffer = {};
				uint32_t frames = 0;
			};
			limen::stl::vector<Retired> retired;
			void retire( VkAccelerationStructureKHR handle, Buffer* buffer = NULL );

			struct {
				limen::stl::stack<VkFence> fences;
				limen::stl::unordered_map<QueueEnum, limen::stl::unordered_map<limen::thread::id_t, limen::stl::stack<VkCommandBuffer>>> commandBuffers;
			} reusable;

			limen::stl::unordered_map<VkCommandBuffer, pod::Checkpoint*> checkpoints;
			// checkpoints are locked, render modes clean up from worker tasks (TSAN found a crash in find)
			void releaseCheckpoint( VkCommandBuffer commandBuffer );

			// queue API calls (submit/waitIdle/present/checkpoint reads) must not overlap on the same VkQueue, even from different threads
			struct QueueLocks {
				std::mutex mutex;
				limen::stl::unordered_map<VkQueue, std::unique_ptr<std::mutex>> locks;
				limen::stl::unordered_map<VkCommandPool, std::unique_ptr<std::mutex>> poolLocks;
				std::mutex frames; // a frame's submit and a copy over what frames read take their timelines' values and submit under it (before a queue's lock), so one always waits on the other
			};
			std::unique_ptr<QueueLocks> queueLocks;

			limen::Window* window;

			struct QueueFamilyIndices {
				uint32_t graphics;
				uint32_t present;
				uint32_t compute;
				uint32_t transfer;
				uint32_t acquire;
			} queueFamilyIndices, queueIndices;
			operator VkDevice() { return this->logicalDevice; };
			
			// helpers
			uint32_t getQueueFamilyIndex( VkQueueFlagBits queueFlags );
			uint32_t getMemoryType( uint32_t typeBits, VkMemoryPropertyFlags properties, VkBool32 *memTypeFound = nullptr );

			VkCommandBuffer createCommandBuffer( VkCommandBufferLevel level, QueueEnum queue, bool begin = true, bool singleton = true );
			void flushCommandBuffer( VkCommandBuffer commandBuffer, QueueEnum queue, bool wait = VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE );
			pod::Checkpoint* markCommandBuffer( VkCommandBuffer commandBuffer, pod::Checkpoint::Type type, const limen::stl::string& name, const limen::stl::string& info );

			CommandBuffer fetchCommandBuffer( QueueEnum queue, bool immediate = VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE );
			CommandBuffer fetchCommandBuffer( QueueEnum queue, VkCommandBufferLevel, bool immediate = VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE );
			void flushCommandBuffer( CommandBuffer& commandBuffer );
			pod::Checkpoint* markCommandBuffer( CommandBuffer& commandBuffer, pod::Checkpoint::Type type, const limen::stl::string& name, const limen::stl::string& info );

			VkFence getFence();
			void destroyFence( VkFence );

			// a copy that isn't waited on is done when the timeline reaches its value, copies to the transfer queue signal the next in submission order
			struct {
				struct Counter {
					std::atomic<uint64_t> value{0};
					Counter() = default;
					Counter( const Counter& other ) : value( other.value.load() ) {}
					Counter& operator=( const Counter& other ) { value = other.value.load(); return *this; }
					uint64_t next() { return ++value; }
					uint64_t last() const { return value.load(); }
				};
				VkSemaphore semaphore = VK_NULL_HANDLE;
				Counter submitted;
			} uploads;
			// each queue's frame submits signal the next of its timeline: a copy over a buffer that frames read (the objects' matrices: one copy, read by the
			// geometry pass and again by the shading pass) waits for them on the GPU, else a transfer queue of its own (Windows drivers') writes it between the two
			struct Frames {
				VkSemaphore semaphore = VK_NULL_HANDLE;
				decltype(uploads)::Counter submitted;
			};
			Frames framesGraphics, framesCompute;
			// submit info for the timelines, must live until vkQueueSubmit; the submit's own waits and signals are copied in before the timelines'
			struct UploadsSubmit {
				static constexpr uint32_t WAITS = 4;
				VkTimelineSemaphoreSubmitInfo timeline{ VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
				uint64_t signalValue = 0;
				VkSemaphore waits[WAITS]{};
				VkPipelineStageFlags stages[WAITS]{};
				uint64_t values[WAITS]{};
				VkSemaphore signals[WAITS]{};
				uint64_t signalValues[WAITS]{};
			};
			void signalUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads );
			// the submit waits at `stage` for every upload submitted before it (a transfer queue of its own runs them beside the frame)
			void submitAfterUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads, VkPipelineStageFlags stage );
			// the submit waits at `stage` for a timeline to reach `value` (none: 0); asked again, the later value
			void waitTimeline( VkSubmitInfo& submitInfo, UploadsSubmit& uploads, VkSemaphore semaphore, uint64_t value, VkPipelineStageFlags stage );
			// a frame's submits to a queue (GRAPHICS or COMPUTE): under the frames' lock each waits for the uploads submitted before it and the last signals the queue's frames timeline
			VkResult submitFrame( QueueEnum queueType, VkSubmitInfo* submits, UploadsSubmit* const* uploads, uint32_t count, VkFence fence );

			ext::vulkan::Buffer createBuffer(
				const void* data,
				VkDeviceSize size,
				VkBufferUsageFlags usage,
				VkMemoryPropertyFlags memoryProperties
			);
			VkResult createBuffer(
				const void* data,
				VkDeviceSize size,
				VkBufferUsageFlags usage,
				VkMemoryPropertyFlags memoryProperties,
				ext::vulkan::Buffer& buffer
			);
			ext::vulkan::Buffer fetchTransientBuffer(
				const void* data,
				VkDeviceSize size,
				VkBufferUsageFlags usage,
				VkMemoryPropertyFlags memoryProperties
			);

			VkQueue getQueue( QueueEnum );
			VkCommandPool getCommandPool( QueueEnum );
			VkQueue getQueue( QueueEnum, limen::thread::id_t );
			VkCommandPool getCommandPool( QueueEnum, limen::thread::id_t );
			std::unique_lock<std::mutex> lockQueue( VkQueue queue );
			std::unique_lock<std::mutex> lockPool( VkCommandPool pool );

			// RAII
			void initialize();
			void destroy();
		private:
			// the stages of initialize(), in order
			void enumerateInstanceExtensions();
			void createInstance( const limen::stl::vector<limen::stl::string>& instanceLayers );
			void setupDebugMessenger();
			void pickPhysicalDevice( limen::stl::vector<VkPhysicalDevice>& physicalDevices );
			void queryPhysicalDevice();
			void planQueues( VkQueueFlags requestedQueueTypes, limen::stl::vector<VkDeviceQueueCreateInfo>& queueCreateInfos, limen::stl::vector<limen::stl::vector<float>>& queuePriorities );
			void createLogicalDevice( const limen::stl::vector<VkPhysicalDevice>& physicalDevices );
			void setupQueues();
			void chooseColorFormat();
			void chooseDepthFormat();
			void createPipelineCache();
			void createAllocator();
			void loadFunctions();
		};
	}
}