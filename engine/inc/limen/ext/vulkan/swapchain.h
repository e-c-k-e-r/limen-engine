#pragma once

#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/rendertarget.h>

namespace ext {
	namespace vulkan {
		struct LIMEN_API Swapchain {
			Device* device = nullptr;
			VkSurfaceKHR surface;
			VkSwapchainKHR swapChain = VK_NULL_HANDLE;

			bool initialized = false;
			uint32_t buffers = {};

			limen::stl::vector<VkSemaphore> presentCompleteSemaphores;
			limen::stl::vector<VkImage> images;
			// surfaceless (no VkSurfaceKHR): offscreen images stand in for swapchain images
			limen::stl::vector<VmaAllocation> allocations;

			// helpers
			VkResult acquireNextImage( uint32_t* imageIndex, VkSemaphore, VkFence = VK_NULL_HANDLE );
			VkResult queuePresent( VkQueue queue, uint32_t imageIndex, VkSemaphore waitSemaphore = VK_NULL_HANDLE );
			
			// RAII
			void initialize( Device& device );
			void destroy();
		};
	}
}