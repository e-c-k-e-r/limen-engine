#pragma once

#include <limen/config.h>

#include <limen/utils/math/matrix.h>

#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
#include <limen/ext/vulkan/vulkan.h> // (FSR is Vulkan's)
namespace ext {
	namespace fsr {
		extern bool LIMEN_API initialized;
		extern bool LIMEN_API frameUpscale;
		extern bool LIMEN_API frameInterpolation;
		
		extern limen::stl::string LIMEN_API preset;

		extern float LIMEN_API sharpness;
		extern pod::Vector2f LIMEN_API jitter;
		extern float LIMEN_API jitterScale;

		void LIMEN_API initialize();
		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API render( VkCommandBuffer );
		void LIMEN_API terminate();

		VkResult acquireNextImage( uint32_t*, VkSemaphore, VkFence = VK_NULL_HANDLE );
		VkResult queuePresent( VkQueue, uint32_t, VkSemaphore = VK_NULL_HANDLE );

		VkResult createSwapchain( VkDevice, VkSwapchainCreateInfoKHR* pCreateInfo, const VkAllocationCallbacks* pAllocator, VkSwapchainKHR* pSwapchain );
		void destroySwapchain( VkDevice, VkSwapchainKHR swapchain, const VkAllocationCallbacks* pAllocator );
		VkResult getSwapchainImages( VkDevice, VkSwapchainKHR swapchain, uint32_t* pSwapchainImageCount, VkImage* pSwapchainImages );
		VkSwapchainKHR getSwapchain( VkSwapchainKHR swapchain );

		ext::vulkan::Texture& getRenderTarget();	
		pod::Matrix4f LIMEN_API getJitterMatrix();
	}
}
#endif