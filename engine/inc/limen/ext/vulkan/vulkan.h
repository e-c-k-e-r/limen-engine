#pragma once

#include <atomic>
#include <limen/ext/vulkan/vk.h>
#include <limen/utils/renderer/backend.h>
#include <limen/ext/vulkan/enums.h>
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/swapchain.h>
#include <limen/ext/vulkan/rendermodes/base.h>

#include <limen/engine/scene/scene.h>

#if LIMEN_USE_CPPTRACE
#include <cpptrace/cpptrace.hpp>
#define VK_REGISTER_HANDLE( handle ) if ( ext::vulkan::settings::validation::checkpoints ) {\
	VK_VALIDATION_MESSAGE("Registered handle: {}: {}", TYPE_NAME(decltype(handle)), (void*) handle);\
	limen::stl::string id = FMT_FORMAT("{}: {}", cpptrace::generate_trace().to_string(), TYPE_NAME(decltype(*this)));\
	ext::vulkan::Resource<std::remove_cvref_t<decltype(handle)>>::add( handle, id ); \
}
#define VK_UNREGISTER_HANDLE( handle ) if ( ext::vulkan::settings::validation::checkpoints ) {\
	VK_VALIDATION_MESSAGE("Unregistered handle: {}: {}", TYPE_NAME(decltype(handle)), (void*) handle);\
	ext::vulkan::Resource<std::remove_cvref_t<decltype(handle)>>::remove( handle );\
}
#else
#define VK_REGISTER_HANDLE( X ) {};
#define VK_UNREGISTER_HANDLE( X ) {};
#endif

namespace limen { namespace renderer { typedef uint32_t SceneId; enum class SceneArray : uint8_t; } } // (limen/utils/renderer/backend.h's)
namespace ext {
	namespace vulkan {
		template<typename T>
		struct Resource {
		public:
			static limen::stl::vector<Resource<T>> handles;

			static void add( T handle, const limen::stl::string& id ) {
				ext::vulkan::Resource<T>::handles.emplace_back( Resource<T>{
					.handle = handle,
					.id = id
				} );
			}
			static void remove( T handle ) {
				auto& v = ext::vulkan::Resource<T>::handles;
				v.erase( std::remove_if( v.begin(), v.end(), [&]( Resource<T>& resource ){
					return handle == resource.handle;
				} ), v.end() );
			}

			T handle;
			limen::stl::string id;
		};

		VkResult CreateDebugUtilsMessengerEXT(
			VkInstance instance,
			const VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo,
			const VkAllocationCallbacks* pAllocator,
			VkDebugUtilsMessengerEXT* pDebugMessenger
		);

		void DestroyDebugUtilsMessengerEXT(
			VkInstance instance,
			VkDebugUtilsMessengerEXT debugMessenger,
			const VkAllocationCallbacks* pAllocator
		);

		VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
			VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
			VkDebugUtilsMessageTypeFlagsEXT messageType,
			const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
			void* pUserData
		);

		extern LIMEN_API PFN_vkGetBufferDeviceAddressKHR vkGetBufferDeviceAddressKHR;
		extern LIMEN_API PFN_vkCreateAccelerationStructureKHR vkCreateAccelerationStructureKHR;
		extern LIMEN_API PFN_vkDestroyAccelerationStructureKHR vkDestroyAccelerationStructureKHR;
		extern LIMEN_API PFN_vkGetAccelerationStructureBuildSizesKHR vkGetAccelerationStructureBuildSizesKHR;
		extern LIMEN_API PFN_vkGetAccelerationStructureDeviceAddressKHR vkGetAccelerationStructureDeviceAddressKHR;
		extern LIMEN_API PFN_vkCmdBuildAccelerationStructuresKHR vkCmdBuildAccelerationStructuresKHR;
		extern LIMEN_API PFN_vkBuildAccelerationStructuresKHR vkBuildAccelerationStructuresKHR;
		extern LIMEN_API PFN_vkCmdWriteAccelerationStructuresPropertiesKHR vkCmdWriteAccelerationStructuresPropertiesKHR;
		extern LIMEN_API PFN_vkCmdCopyAccelerationStructureKHR vkCmdCopyAccelerationStructureKHR;
		extern LIMEN_API PFN_vkCmdSetCheckpointNV vkCmdSetCheckpointNV;
		extern LIMEN_API PFN_vkGetQueueCheckpointDataNV vkGetQueueCheckpointDataNV;

		limen::stl::string LIMEN_API retrieveCheckpoint( VkQueue queue );
		bool LIMEN_API deviceLost( VkResult ); // true (and the device marked lost, the renderer recreated at the next frame) for ERROR_DEVICE_LOST or a wait that ran out
		limen::stl::string LIMEN_API errorString( VkResult result );
		VkSampleCountFlagBits LIMEN_API sampleCount( uint8_t );

		typedef VmaAllocator Allocator;

		namespace settings {
			constexpr size_t maxViews = 6;

			extern LIMEN_API float version;
			using limen::renderer::settings::width;
			using limen::renderer::settings::height;
			using limen::renderer::settings::msaa;

			extern LIMEN_API size_t viewCount;
			extern LIMEN_API size_t gpuID;
			extern LIMEN_API size_t scratchBufferAlignment;
			extern LIMEN_API size_t scratchBufferInitialSize;
			extern LIMEN_API size_t defaultTimeout;

			extern LIMEN_API VkFilter swapchainUpscaleFilter;

			namespace requested {
				extern LIMEN_API limen::stl::vector<limen::stl::string> deviceFeatures;
				extern LIMEN_API limen::stl::vector<limen::stl::string> deviceExtensions;
				extern LIMEN_API limen::stl::vector<limen::stl::string> instanceExtensions;
				extern LIMEN_API ext::json::Value featureChain;
			}
			

			namespace experimental {
				using limen::renderer::settings::experimental::dedicatedThread;
				extern LIMEN_API bool rebuildOnTickBegin;
				extern LIMEN_API bool batchQueueSubmissions;
				extern LIMEN_API bool enableMultiGPU;
				extern LIMEN_API bool memoryBudgetBit;
				extern LIMEN_API bool registerRenderMode;
				extern LIMEN_API bool skipRenderOnRebuild;
			}

			namespace validation {
				extern LIMEN_API bool enabled;
				extern LIMEN_API bool messages;
				extern LIMEN_API bool checkpoints;
				extern LIMEN_API limen::stl::vector<limen::stl::string> filters;
			}

			namespace invariant {
				extern LIMEN_API bool deviceAddressing;

				extern LIMEN_API bool waitOnRenderEnd;
				extern LIMEN_API bool individualPipelines;
				extern LIMEN_API bool multithreadedRecording;

				extern LIMEN_API limen::stl::string deferredMode;
				extern LIMEN_API bool multiview;
			}

			namespace pipelines {
				extern LIMEN_API bool deferred;
				extern LIMEN_API bool vsync;
				extern LIMEN_API bool hdr;
				extern LIMEN_API bool culling;
				extern LIMEN_API bool occlusion; // (builds the pyramid of the frame's depth: the culling does not read it yet, for it needs the camera of the frame the depth came from; needs `culling`)
				extern LIMEN_API bool bloom;
				extern LIMEN_API bool dof;
				extern LIMEN_API bool rt;
				extern LIMEN_API bool postProcess;
				extern LIMEN_API bool fsr;

				namespace names {
					extern LIMEN_API limen::stl::string deferred;
					extern LIMEN_API limen::stl::string vsync;
					extern LIMEN_API limen::stl::string hdr;
					extern LIMEN_API limen::stl::string culling;
					extern LIMEN_API limen::stl::string bloom;
					extern LIMEN_API limen::stl::string dof;
					extern LIMEN_API limen::stl::string rt;
					extern LIMEN_API limen::stl::string postProcess;
					extern LIMEN_API limen::stl::string fsr;
				}
			}

			namespace formats {
				extern LIMEN_API VkColorSpaceKHR colorSpace;
				extern LIMEN_API ext::vulkan::enums::Format::type_t color;
				extern LIMEN_API ext::vulkan::enums::Format::type_t depth;
				// what the swapchain's format and colour space take (the blit's display()): 0 linear (an _SRGB format encodes it), 1 sRGB
				// encoded by the blit, 2 scRGB (linear, 1 = 80 nits), 3 PQ
				uint32_t LIMEN_API encoding();
			}
		}
		namespace states {
			extern LIMEN_API bool initialized;
			using limen::renderer::states::rebuild;
			using limen::renderer::states::resized;
			using limen::renderer::states::rerecord;
			extern LIMEN_API uint32_t currentBuffer;
			extern LIMEN_API uint32_t imageIndex;
			
			extern LIMEN_API uint32_t frameAccumulate;
			extern LIMEN_API bool frameAccumulateReset;
			extern LIMEN_API uint32_t frameSkip;
			extern LIMEN_API std::atomic<bool> lost; // the device was lost: nothing is drawn until the renderer is recreated
		}

		extern LIMEN_API Device device;

		extern LIMEN_API Allocator allocator;
		extern LIMEN_API Swapchain swapchain;
		extern LIMEN_API std::mutex mutex;

	//	extern LIMEN_API RenderMode* currentRenderMode;
		extern LIMEN_API limen::stl::vector<RenderMode*> renderModes;
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, RenderMode*> renderModesMap;
		extern LIMEN_API limen::ThreadUnique<RenderMode*> currentRenderMode;

		extern LIMEN_API Buffer scratchBuffer;

		bool LIMEN_API hasRenderMode( const limen::stl::string&, bool = true );
		RenderMode& LIMEN_API addRenderMode( RenderMode*, const limen::stl::string& = "" );
		RenderMode& LIMEN_API getRenderMode( const limen::stl::string&, bool = true );
		limen::stl::vector<RenderMode*> LIMEN_API getRenderModes( const limen::stl::string&, bool = true );
		limen::stl::vector<RenderMode*> LIMEN_API getRenderModes( const limen::stl::vector<limen::stl::string>&, bool = true );
		void LIMEN_API removeRenderMode( RenderMode*, bool = true );
		// out of what is drawn and found by name, not destroyed: one freed later (an unloaded scene's: the GC frees it a frame on, after the next scene's is created)
		void LIMEN_API unregisterRenderMode( RenderMode* );
		// a renderer scene's array (limen::renderer::uploadArray), which the engine's graph graphics alias until they are the backend's
		Buffer& LIMEN_API sceneArray( limen::renderer::SceneId, limen::renderer::SceneArray );
		RenderMode* LIMEN_API getCurrentRenderMode();
		RenderMode* LIMEN_API getCurrentRenderMode( limen::thread::id_t );
		void LIMEN_API setCurrentRenderMode( RenderMode* renderMode );
		void LIMEN_API setCurrentRenderMode( RenderMode* renderMode,  limen::thread::id_t );

		void LIMEN_API initialize( bool = false );
		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API destroy( bool = false );
		
		void LIMEN_API synchronize( uint8_t = 0b11 );
		// until the frames that were submitted together (the render modes that are batched have these fences, and not their own) are done
		void LIMEN_API synchronizeBatched();
		void LIMEN_API flushCommandBuffers();

		limen::stl::string LIMEN_API allocatorStats();
		ext::vulkan::enums::Format::type_t LIMEN_API formatFromString( const limen::stl::string& );
	}
}

template<typename T> limen::stl::vector<ext::vulkan::Resource<T>> ext::vulkan::Resource<T>::handles;