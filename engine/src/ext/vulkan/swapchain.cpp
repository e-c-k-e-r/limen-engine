#if LIMEN_USE_VULKAN

#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/vulkan/swapchain.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/utils/window/window.h>
#include <limen/ext/ffx/fsr.h>

VkResult ext::vulkan::Swapchain::acquireNextImage( uint32_t* imageIndex, VkSemaphore presentCompleteSemaphore, VkFence acquireFence ) {
	if ( device && device->surfaceless ) {
		*imageIndex = ext::vulkan::states::currentBuffer;
		return VK_SUCCESS;
	}
#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	if ( ext::fsr::frameInterpolation ) {
		return ext::fsr::acquireNextImage( imageIndex, presentCompleteSemaphore, acquireFence );
	}
#endif

	return vkAcquireNextImageKHR( *device, swapChain, VK_DEFAULT_FENCE_TIMEOUT, presentCompleteSemaphore, acquireFence, imageIndex );
}

VkResult ext::vulkan::Swapchain::queuePresent( VkQueue queue, uint32_t imageIndex, VkSemaphore waitSemaphore ) {
	if ( device && device->surfaceless ) return VK_SUCCESS;
#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	if ( ext::fsr::frameInterpolation ) {
		return ext::fsr::queuePresent( queue, imageIndex, waitSemaphore );
	}
#endif
	VkPresentInfoKHR presentInfo = {};
	presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	presentInfo.pNext = NULL;
	presentInfo.swapchainCount = 1;
	presentInfo.pSwapchains = &swapChain;
	presentInfo.pImageIndices = &imageIndex;
	// Check if a wait semaphore has been specified to wait for before presenting the image
	if ( waitSemaphore != VK_NULL_HANDLE ) {
		presentInfo.pWaitSemaphores = &waitSemaphore;
		presentInfo.waitSemaphoreCount = 1;
	}
	return vkQueuePresentKHR(queue, &presentInfo);
}

void ext::vulkan::Swapchain::initialize( Device& device ) {
	// Bind
	{
		this->device = &device;
//		if ( width == 0 ) width = ext::vulkan::settings::width;
//		if ( height == 0 ) height = ext::vulkan::settings::height;
	}
	// a pool of offscreen images and presenting is a no-op
	if ( device.surfaceless ) {
		// a re-initialization (e.g. a resize) replaces the previous pool
		for ( size_t i = 0; i < images.size(); ++i ) {
			if ( images[i] != VK_NULL_HANDLE ) {
				vmaDestroyImage( ext::vulkan::allocator, images[i], allocations[i] );
				VK_UNREGISTER_HANDLE( images[i] );
			}
		}
		images.clear();
		allocations.clear();

		buffers = 2;
		images.resize( buffers );
		allocations.resize( buffers );

		auto size = device.window->getSize();
		for ( auto i = 0u; i < buffers; ++i ) {
			VkImageCreateInfo imageCreateInfo = {};
			imageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
			imageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
			imageCreateInfo.format = ext::vulkan::settings::formats::color;
			imageCreateInfo.extent = {
				static_cast<uint32_t>( size[0] ),
				static_cast<uint32_t>( size[1] ),
				1
			};
			imageCreateInfo.mipLevels = 1;
			imageCreateInfo.arrayLayers = 1;
			imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
			imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
			imageCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
			imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

			VmaAllocationCreateInfo allocationCreateInfo = {};
			allocationCreateInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

			VK_CHECK_RESULT(vmaCreateImage( ext::vulkan::allocator, &imageCreateInfo, &allocationCreateInfo, &images[i], &allocations[i], nullptr ));
			VK_REGISTER_HANDLE( images[i] );
		}
		LIMEN_MSG_INFO("Surfaceless swapchain: {} offscreen image(s) at {}x{}", buffers, size[0], size[1] );
		return;
	}
	// Set present
	VkPresentModeKHR swapchainPresentMode = VK_PRESENT_MODE_FIFO_KHR;
	{
		// Get available present modes
		uint32_t presentModeCount;
		VK_CHECK_RESULT(vkGetPhysicalDeviceSurfacePresentModesKHR(device.physicalDevice, device.surface, &presentModeCount, NULL));
		assert(presentModeCount > 0);

		limen::stl::vector<VkPresentModeKHR> presentModes(presentModeCount);
		VK_CHECK_RESULT(vkGetPhysicalDeviceSurfacePresentModesKHR(device.physicalDevice, device.surface, &presentModeCount, presentModes.data()));
	#if 1
		if ( settings::pipelines::vsync ) {
			swapchainPresentMode = VK_PRESENT_MODE_FIFO_KHR;
			for ( size_t i = 0; i < presentModeCount; i++ ) {
				if ( presentModes[i] == VK_PRESENT_MODE_MAILBOX_KHR ) {
					swapchainPresentMode = VK_PRESENT_MODE_MAILBOX_KHR;
					break;
				}
			}
		} else {
			swapchainPresentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
			for ( size_t i = 0; i < presentModeCount; i++ ) {
				if ( presentModes[i] == VK_PRESENT_MODE_FIFO_RELAXED_KHR ) {
					swapchainPresentMode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
					break;
				}
			}
		}
	#else
		if ( !settings::pipelines::vsync ) {
			for ( size_t i = 0; i < presentModeCount; i++ ) {
				if ( presentModes[i] == VK_PRESENT_MODE_MAILBOX_KHR ) {
					swapchainPresentMode = VK_PRESENT_MODE_MAILBOX_KHR;
					break;
				}
				if ( (swapchainPresentMode != VK_PRESENT_MODE_MAILBOX_KHR) && (presentModes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) )
					swapchainPresentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
			}
		}
	#endif
	
		switch ( swapchainPresentMode ) {
			case VK_PRESENT_MODE_IMMEDIATE_KHR: VK_VALIDATION_MESSAGE("Swapchain present mode: VK_PRESENT_MODE_IMMEDIATE_KHR"); break;
			case VK_PRESENT_MODE_MAILBOX_KHR: VK_VALIDATION_MESSAGE("Swapchain present mode: VK_PRESENT_MODE_MAILBOX_KHR"); break;
			case VK_PRESENT_MODE_FIFO_KHR: VK_VALIDATION_MESSAGE("Swapchain present mode: VK_PRESENT_MODE_FIFO_KHR"); break;
			case VK_PRESENT_MODE_FIFO_RELAXED_KHR: VK_VALIDATION_MESSAGE("Swapchain present mode: VK_PRESENT_MODE_FIFO_RELAXED_KHR"); break;
			default: VK_VALIDATION_MESSAGE("Swapchain present mode: {}", swapchainPresentMode);
		}
	}
	// Set extent
	VkExtent2D swapchainExtent = {};
	{
		VkSurfaceCapabilitiesKHR capabilities;
		vkGetPhysicalDeviceSurfaceCapabilitiesKHR( device.physicalDevice, device.surface, &capabilities );
		if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
			swapchainExtent = capabilities.currentExtent;
		} else {
			auto size = device.window->getSize();
			swapchainExtent.width = std::max(capabilities.minImageExtent.width, std::min(capabilities.maxImageExtent.width, (uint32_t)(size[0])));
			swapchainExtent.height = std::max(capabilities.minImageExtent.height, std::min(capabilities.maxImageExtent.height, (uint32_t)(size[1])));
		}
	}
	// Create (re)swap chain
	{
		VkSwapchainKHR oldSwapchain = swapChain;

		// Get physical device surface properties and formats
		VkSurfaceCapabilitiesKHR surfCaps;
		VK_CHECK_RESULT(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physicalDevice, device.surface, &surfCaps));

		// Determine the number of images
		uint32_t desiredNumberOfSwapchainImages = surfCaps.minImageCount + 1;
		if ( (surfCaps.maxImageCount > 0) && (desiredNumberOfSwapchainImages > surfCaps.maxImageCount) ) {
			desiredNumberOfSwapchainImages = surfCaps.maxImageCount;
		}

		// Find the transformation of the surface
		VkSurfaceTransformFlagsKHR preTransform;
		if ( surfCaps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ) {
			// We prefer a non-rotated transform
			preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
		} else
			preTransform = surfCaps.currentTransform;

		// Find a supported composite alpha format (not all devices support alpha opaque)
		VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
		// Simply select the first composite alpha format available
		limen::stl::vector<VkCompositeAlphaFlagBitsKHR> compositeAlphaFlags = {
			VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
			VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
			VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
			VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
		};
		for ( auto& compositeAlphaFlag : compositeAlphaFlags ) {
			if ( surfCaps.supportedCompositeAlpha & compositeAlphaFlag ) {
				compositeAlpha = compositeAlphaFlag;
				break;
			};
		}

		VkSwapchainCreateInfoKHR swapchainCI = {};
		swapchainCI.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
		swapchainCI.pNext = NULL;
		swapchainCI.surface = device.surface;
		swapchainCI.minImageCount = desiredNumberOfSwapchainImages;
		swapchainCI.imageFormat = ext::vulkan::settings::formats::color; // device.formats.color;
		swapchainCI.imageColorSpace = ext::vulkan::settings::formats::colorSpace; // device.formats.space;
		swapchainCI.imageExtent = { swapchainExtent.width, swapchainExtent.height };
		swapchainCI.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		swapchainCI.preTransform = (VkSurfaceTransformFlagBitsKHR)preTransform;
		swapchainCI.imageArrayLayers = 1;
		swapchainCI.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
		swapchainCI.queueFamilyIndexCount = 0;
		swapchainCI.pQueueFamilyIndices = NULL;
		swapchainCI.presentMode = swapchainPresentMode;
		swapchainCI.oldSwapchain = oldSwapchain;
		// Setting clipped to VK_TRUE allows the implementation to discard rendering outside of the surface area
		swapchainCI.clipped = VK_TRUE;
		swapchainCI.compositeAlpha = compositeAlpha;

		// Enable transfer source on swap chain images if supported
		if (surfCaps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) {
			swapchainCI.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		}

		// Enable transfer destination on swap chain images if supported
		if (surfCaps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) {
			swapchainCI.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		}

	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		VK_CHECK_RESULT(ext::fsr::createSwapchain( device.logicalDevice, &swapchainCI, nullptr, &swapChain ));
	#else
		VK_CHECK_RESULT(vkCreateSwapchainKHR( device.logicalDevice, &swapchainCI, nullptr, &swapChain ));
	#endif
	//	VK_REGISTER_HANDLE( swapchainCI );

		// If an existing swap chain is re-created, destroy the old swap chain
		// This also cleans up all the presentable images
		if ( oldSwapchain != VK_NULL_HANDLE ) {
			#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
				ext::fsr::destroySwapchain( device.logicalDevice, oldSwapchain, nullptr);
			#else
				vkDestroySwapchainKHR( device.logicalDevice, oldSwapchain, nullptr);
			#endif
		//	VK_UNREGISTER_HANDLE( oldSwapchain );
		}
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		VK_CHECK_RESULT(ext::fsr::getSwapchainImages( device.logicalDevice, swapChain, &buffers, NULL));
	#else
		VK_CHECK_RESULT(vkGetSwapchainImagesKHR( device.logicalDevice, swapChain, &buffers, NULL));
	#endif
	}
	// Bind images
	{
		images.resize( buffers );
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		VK_CHECK_RESULT(ext::fsr::getSwapchainImages( device, swapChain, &buffers, images.data()));
	#else
		VK_CHECK_RESULT(vkGetSwapchainImagesKHR( device, swapChain, &buffers, images.data()));
	#endif
	}
}

void ext::vulkan::Swapchain::destroy() {
	if ( !device ) return;

	if ( device->surfaceless ) {
		// offscreen images are regular VMA allocations; image and memory go together
		for ( size_t i = 0; i < swapchain.images.size(); ++i ) {
			if ( swapchain.images[i] != VK_NULL_HANDLE ) {
				vmaDestroyImage( ext::vulkan::allocator, swapchain.images[i], swapchain.allocations[i] );
				VK_UNREGISTER_HANDLE( swapchain.images[i] );
				swapchain.images[i] = VK_NULL_HANDLE;
			}
		}
		swapchain.images.clear();
		swapchain.allocations.clear();
		device = VK_NULL_HANDLE;
		return;
	}

	for ( auto& image : swapchain.images ) {
		// vkDestroyImage( *device, image, nullptr ); // destroyed via vkDestroySwapchainKHR
		//VK_UNREGISTER_HANDLE( image );
		image = VK_NULL_HANDLE;
	}
	swapchain.images.clear();
	if ( swapChain != VK_NULL_HANDLE ) {
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		ext::fsr::destroySwapchain( *device, swapChain, nullptr );
	#else
		vkDestroySwapchainKHR( *device, swapChain, nullptr);
	#endif
	//	VK_UNREGISTER_HANDLE( swapChain )
	}

	swapChain = VK_NULL_HANDLE;
	device = VK_NULL_HANDLE;
}

#endif