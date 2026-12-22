#pragma once
#if LIMEN_USE_VULKAN

// Shared screenshot readback, used by render-mode attachments and by textures.
// The copy stays in-format: blitting a 128-bit RGBA image into an 8-bit one is not a legal pair,
// it produced garbage on some drivers and wedged the GPU on others, so narrowing to 8-bit RGBA
// happens here on the CPU instead. A linear image may only sit in UNDEFINED/GENERAL (parking it in
// TRANSFER_DST_OPTIMAL makes RADV drop the copy silently, which is why readbacks came back all
// zero), and its rows are padded, so the read walks vkGetImageSubresourceLayout's row pitch.
// Both known copies were clones of each other, which is how the bugs spread -- keep it in one place.

#include <limen/utils/image/image.h>
#include <limen/utils/memory/memcpy.h>

namespace ext::vulkan::readback {
	inline size_t pixelSize( VkFormat format ) {
		switch ( format ) {
			case VK_FORMAT_R8G8B8A8_UNORM:
			case VK_FORMAT_R8G8B8A8_SRGB:
			case VK_FORMAT_B8G8R8A8_UNORM:
			case VK_FORMAT_B8G8R8A8_SRGB: return 4;
			case VK_FORMAT_R16G16B16A16_UNORM:
			case VK_FORMAT_R16G16B16A16_SFLOAT: return 8;
			case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
			default: return 0;
		}
	}
	inline uint8_t clampByte( float v ) { return (uint8_t)(MIN(MAX(v, 0.0f), 1.0f) * 255.0f); }
	inline float halfToFloat( uint16_t h ) { // like utils/image/image.cpp's helper, plus the sign bit
		uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
		if ( exp == 0 ) return sign ? -1e-30f : 0.0f; // zero and denormals, both under a byte's step
		if ( exp == 0x1F ) return sign ? -1e30f : 1e30f;
		uint32_t f = (sign << 31) | ((exp + (127 - 15)) << 23) | (mant << 13);
		float v;
		limen::stl::memcpy(&v, &f, sizeof(float));
		return v;
	}
	inline void convertRow( const uint8_t* src, uint8_t* dst, uint32_t width, VkFormat format, size_t bytes ) {
		switch ( bytes ) {
			case 4: {
				if ( format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB ) {
					for ( uint32_t x = 0; x < width; ++x ) {
						dst[x*4+0] = src[x*4+2];
						dst[x*4+1] = src[x*4+1];
						dst[x*4+2] = src[x*4+0];
						dst[x*4+3] = src[x*4+3];
					}
				} else limen::stl::memcpy(dst, src, (size_t)width * 4);
			} break;
			case 8: {
				const uint16_t* h = (const uint16_t*)src;
				const bool unorm = (format == VK_FORMAT_R16G16B16A16_UNORM);
				for ( size_t i = 0; i < (size_t)width * 4; ++i ) dst[i] = unorm ? (uint8_t)(h[i] >> 8) : clampByte(halfToFloat(h[i]));
			} break;
			case 16: {
				const float* f = (const float*)src;
				for ( size_t i = 0; i < (size_t)width * 4; ++i ) dst[i] = clampByte(f[i]);
			} break;
			default: break;
		}
	}
	// transfer-source optimal + transfer-destination linear, and a format the converter knows
	inline bool usable( VkPhysicalDevice physicalDevice, VkFormat format ) {
		if ( !physicalDevice || !pixelSize(format) ) return false;
		VkFormatProperties properties;
		vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &properties);
		if ( !(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) ) return false;
		return (properties.linearTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT) != 0;
	}
	// the staging image: linear so the CPU can read it, GENERAL because that is all a linear image
	// is allowed to sit in, UNDEFINED initial layout because GENERAL is not a legal one.
	// `depth` 0 asks for a 2D staging image; a 3D source must be copied into a 3D destination, so
	// volumetric readers pass 1 to get a single-slice 3D target (a 3D->2D copy is not a legal pair).
	inline void linearDst( VkImageCreateInfo& createInfo, VkFormat format, uint32_t width, uint32_t height, uint32_t depth = 0 ) {
		createInfo = {};
		createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
		createInfo.imageType = depth ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
		createInfo.format = format;
		createInfo.extent = { width, height, depth ? depth : 1 };
		createInfo.mipLevels = 1;
		createInfo.arrayLayers = 1;
		createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
		createInfo.tiling = VK_IMAGE_TILING_LINEAR;
		createInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	}
	inline void subresource( VkImageMemoryBarrier& barrier, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout, VkAccessFlags srcAccess, VkAccessFlags dstAccess, uint32_t layer = 0, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT ) {
		barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.subresourceRange.aspectMask = aspect;
		barrier.subresourceRange.baseMipLevel = 0;
		barrier.subresourceRange.levelCount = 1;
		barrier.subresourceRange.baseArrayLayer = layer;
		barrier.subresourceRange.layerCount = 1;
		barrier.image = image;
		barrier.srcAccessMask = srcAccess;
		barrier.dstAccessMask = dstAccess;
		barrier.oldLayout = oldLayout;
		barrier.newLayout = newLayout;
	}
	// mapped staging memory -> 8-bit RGBA image, walking the row pitch (never width*bpp: rows are padded)
	inline pod::Image toImage( VkDevice logicalDevice, VkImage staging, const uint8_t* data, VkFormat format, uint32_t width, uint32_t height ) {
		pod::Image image;
		size_t bytes = pixelSize(format);
		if ( !bytes || !data || !width || !height ) return image;
		VkImageSubresource sub { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
		VkSubresourceLayout layout{};
		vkGetImageSubresourceLayout( logicalDevice, staging, &sub, &layout );
		pod::Image::container_t pixels((size_t)width * height * 4);
		for ( uint32_t y = 0; y < height; ++y )
			convertRow( data + (size_t)y * layout.rowPitch, &pixels[(size_t)y * width * 4], width, format, bytes );
		limen::image::load( image, pixels, { width, height }, 8, 4, false );
		return image;
	}
}

#endif
