#pragma once

#include <uf/ext/vulkan/vk.h>
#include <atomic>
#include <uf/ext/vulkan/buffer.h>
#include <uf/utils/window/window.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/thread/perthread.h>
#include <uf/utils/memory/stack.h>
#include <uf/utils/debug/checkpoint.h>

namespace ext {
	namespace vulkan {
		// vulkan:Instance.ExtensionsEnabled, vulkan:Device.ExtensionsEnabled, vulkan:Device.FeaturesEnabled: what was enabled, by name
		struct UF_API Enabled {
			uf::stl::vector<uf::stl::string> names;
			static const uf::property::Table& properties();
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
			uf::thread::id_t threadId{uf::thread::current_id()};
			bool afterUploads{false};
			
			pod::Checkpoint* checkpoint = NULL;

			operator VkCommandBuffer() { return handle; }
		};

		struct DescriptorAllocator {
			VkDevice device = VK_NULL_HANDLE;
			VkDescriptorPool currentPool = VK_NULL_HANDLE;
			uf::stl::vector<VkDescriptorPool> usedPools;

			uf::stl::vector<VkDescriptorPoolSize> poolSizes = {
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
			uf::stl::unordered_map<VkDescriptorType, uint32_t> perSet;
			static constexpr uint32_t SETS_PER_POOL_OF_LARGEST = 8;

			void initialize( VkDevice );
			void destroy();
			void reserve( const VkDescriptorSetLayoutBinding* bindings, size_t count );
			VkDescriptorPool createPool();
			bool allocate( VkDescriptorSet* set, VkDescriptorSetLayout layout, uint32_t variableCount = 0 );
		};

		// one layout per distinct descriptor set, shared by pipelines that say the same
		struct DescriptorLayoutCache {
			uf::stl::unordered_map<uf::stl::string, VkDescriptorSetLayout> layouts;
			VkDevice device = VK_NULL_HANDLE;
			// the layout of these bindings (and their flags, one each), created if missing
			VkDescriptorSetLayout get( DescriptorAllocator& allocator, const uf::stl::vector<VkDescriptorSetLayoutBinding>& bindings, const uf::stl::vector<VkDescriptorBindingFlags>& flags, bool updateAfterBind );
			void destroy();
			size_t size() const { return layouts.size(); }
		};

		struct Texture;

		struct UF_API Device {
			VkInstance instance;
			VkDebugUtilsMessengerEXT debugMessenger;
			VkSurfaceKHR surface;
			bool surfaceless = false;
			VkPhysicalDevice physicalDevice;
			VkDevice logicalDevice;
			struct {
				uf::ThreadUnique<VkCommandPool> graphics;
				uf::ThreadUnique<VkCommandPool> compute;
				uf::ThreadUnique<VkCommandPool> transfer;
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
					uf::stl::vector<VkExtensionProperties> instance;
					uf::stl::vector<VkExtensionProperties> device;
				} properties;
				struct {
					uf::stl::vector<uf::stl::string> instance;
					uf::stl::vector<uf::stl::string> device;
				} supported;
				struct {
					uf::stl::unordered_map<uf::stl::string, bool> instance;
					uf::stl::unordered_map<uf::stl::string, bool> device;
				} enabled;
			} extensions;
			
			VkPipelineCache pipelineCache;
			size_t pipelineCacheSaved = 0;
			void savePipelineCache();
			void savePipelineCacheAsync();
			DescriptorAllocator descriptorAllocator;
			DescriptorLayoutCache descriptorLayouts;

			uf::stl::vector<VkQueueFamilyProperties> queueFamilyProperties;
			
			struct {
				uf::ThreadUnique<VkQueue> graphics;
				uf::ThreadUnique<VkQueue> present;
				uf::ThreadUnique<VkQueue> compute;
				uf::ThreadUnique<VkQueue> transfer;
				uf::ThreadUnique<VkQueue> acquire;
			} queues;
			
			struct {
				struct CommandBuffer {
					uf::stl::vector<VkCommandBuffer> commandBuffers;
					uf::stl::vector<VkFence> fences;
				};

				uf::stl::unordered_map<QueueEnum, uf::stl::unordered_map<uf::thread::id_t, CommandBuffer>> commandBuffers;
				
				uf::stl::vector<Buffer> buffers;
				uf::stl::vector<AccelerationStructure> ass;
				uf::stl::vector<Texture> textures;
			} transient;

			struct Retired {
				VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
				Buffer buffer = {};
				uint32_t frames = 0;
			};
			uf::stl::vector<Retired> retired;
			void retire( VkAccelerationStructureKHR handle, Buffer* buffer = NULL );

			struct {
				uf::stl::stack<VkFence> fences;
				uf::stl::unordered_map<QueueEnum, uf::stl::unordered_map<uf::thread::id_t, uf::stl::stack<VkCommandBuffer>>> commandBuffers;
			} reusable;

			uf::stl::unordered_map<VkCommandBuffer, pod::Checkpoint*> checkpoints;
			// checkpoints are locked, render modes clean up from worker tasks (TSAN found a crash in find)
			void releaseCheckpoint( VkCommandBuffer commandBuffer );

			// queue API calls (submit/waitIdle/present/checkpoint reads) must not overlap on the same VkQueue, even from different threads
			struct QueueLocks {
				std::mutex mutex;
				uf::stl::unordered_map<VkQueue, std::unique_ptr<std::mutex>> locks;
				uf::stl::unordered_map<VkCommandPool, std::unique_ptr<std::mutex>> poolLocks;
			};
			std::unique_ptr<QueueLocks> queueLocks;

			uf::Window* window;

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
			pod::Checkpoint* markCommandBuffer( VkCommandBuffer commandBuffer, pod::Checkpoint::Type type, const uf::stl::string& name, const uf::stl::string& info );

			CommandBuffer fetchCommandBuffer( QueueEnum queue, bool immediate = VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE );
			CommandBuffer fetchCommandBuffer( QueueEnum queue, VkCommandBufferLevel, bool immediate = VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE );
			void flushCommandBuffer( CommandBuffer& commandBuffer );
			pod::Checkpoint* markCommandBuffer( CommandBuffer& commandBuffer, pod::Checkpoint::Type type, const uf::stl::string& name, const uf::stl::string& info );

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
			// submit info for the timeline, must live until vkQueueSubmit
			struct UploadsSubmit {
				VkTimelineSemaphoreSubmitInfo timeline{ VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
				uint64_t signalValue = 0, waitValue = 0;
				VkPipelineStageFlags waitStage = 0;
			};
			void signalUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads );
			void submitAfterUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads, VkPipelineStageFlags stage );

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
			VkQueue getQueue( QueueEnum, uf::thread::id_t );
			VkCommandPool getCommandPool( QueueEnum, uf::thread::id_t );
			std::unique_lock<std::mutex> lockQueue( VkQueue queue );
			std::unique_lock<std::mutex> lockPool( VkCommandPool pool );

			// RAII
			void initialize();
			void destroy();
		private:
			// the stages of initialize(), in order
			void enumerateInstanceExtensions();
			void createInstance( const uf::stl::vector<uf::stl::string>& instanceLayers );
			void setupDebugMessenger();
			void pickPhysicalDevice( uf::stl::vector<VkPhysicalDevice>& physicalDevices );
			void queryPhysicalDevice();
			void planQueues( VkQueueFlags requestedQueueTypes, uf::stl::vector<VkDeviceQueueCreateInfo>& queueCreateInfos, uf::stl::vector<uf::stl::vector<float>>& queuePriorities );
			void createLogicalDevice( const uf::stl::vector<VkPhysicalDevice>& physicalDevices );
			void setupQueues();
			void chooseColorFormat();
			void chooseDepthFormat();
			void createPipelineCache();
			void createAllocator();
			void loadFunctions();
		};
	}
}