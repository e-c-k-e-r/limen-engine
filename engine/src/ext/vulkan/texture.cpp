#if LIMEN_USE_VULKAN
#include <bitset>
#include <limen/ext/vulkan/texture.h>
#include <limen/ext/vulkan/texturetable.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/utils/image/image.h>
#include "./readback.inl" // shared with RenderMode::screenshot: same readback, same traps
#include <limen/ext/vulkan/vulkan.h>

ext::vulkan::Texture2D ext::vulkan::Texture2D::empty;
ext::vulkan::Texture3D ext::vulkan::Texture3D::empty;
ext::vulkan::TextureCube ext::vulkan::TextureCube::empty;

VkFormat ext::vulkan::Texture::DefaultFormat = VK_FORMAT_R8G8B8A8_UNORM;

limen::stl::vector<ext::vulkan::Sampler> ext::vulkan::Sampler::samplers;

namespace {
	void enforceFilterFromFormat( ext::vulkan::Sampler::Descriptor& descriptor, VkFormat format ) {
		switch ( format ) {
			case VK_FORMAT_R8_UINT:
			case VK_FORMAT_R8_SINT:
			case VK_FORMAT_R8G8_UINT:
			case VK_FORMAT_R8G8_SINT:
			case VK_FORMAT_R8G8B8_UINT:
			case VK_FORMAT_R8G8B8_SINT:
			case VK_FORMAT_B8G8R8_UINT:
			case VK_FORMAT_B8G8R8_SINT:
			case VK_FORMAT_R8G8B8A8_UINT:
			case VK_FORMAT_R8G8B8A8_SINT:
			case VK_FORMAT_B8G8R8A8_UINT:
			case VK_FORMAT_B8G8R8A8_SINT:
			case VK_FORMAT_R16_UINT:
			case VK_FORMAT_R16_SINT:
			case VK_FORMAT_R16G16_UINT:
			case VK_FORMAT_R16G16_SINT:
			case VK_FORMAT_R16G16B16_UINT:
			case VK_FORMAT_R16G16B16_SINT:
			case VK_FORMAT_R16G16B16A16_UINT:
			case VK_FORMAT_R16G16B16A16_SINT:
			case VK_FORMAT_R32_UINT:
			case VK_FORMAT_R32_SINT:
			case VK_FORMAT_R32G32_UINT:
			case VK_FORMAT_R32G32_SINT:
			case VK_FORMAT_R32G32B32_UINT:
			case VK_FORMAT_R32G32B32_SINT:
			case VK_FORMAT_R32G32B32A32_UINT:
			case VK_FORMAT_R32G32B32A32_SINT:
			case VK_FORMAT_R64_UINT:
			case VK_FORMAT_R64_SINT:
			case VK_FORMAT_R64G64_UINT:
			case VK_FORMAT_R64G64_SINT:
			case VK_FORMAT_R64G64B64_UINT:
			case VK_FORMAT_R64G64B64_SINT:
			case VK_FORMAT_R64G64B64A64_UINT:
			case VK_FORMAT_R64G64B64A64_SINT:
			case VK_FORMAT_S8_UINT:
			case VK_FORMAT_D16_UNORM_S8_UINT:
			case VK_FORMAT_D24_UNORM_S8_UINT:
			case VK_FORMAT_D32_SFLOAT_S8_UINT:
				descriptor.filter.min = VK_FILTER_NEAREST;
				descriptor.filter.mag = VK_FILTER_NEAREST;
			break;
		}
	}
}

ext::vulkan::Sampler ext::vulkan::Sampler::retrieve( const ext::vulkan::Sampler::Descriptor& info ) {
	auto& device = ext::vulkan::device;
	ext::vulkan::Sampler sampler;
	for ( auto& s : samplers ) {
		if ( memcmp( &info, &s.descriptor, sizeof(info) - sizeof(VkDescriptorImageInfo) ) != 0 ) continue;
		sampler = s;
		goto RETRIEVE_RETURN;
	/*
		auto& d = s.descriptor;
		if ( d.filter.min != info.filter.min || d.filter.mag != info.filter.mag || d.filter.borderColor != info.filter.borderColor ) continue;
		if ( d.addressMode.unnormalizedCoordinates != info.addressMode.unnormalizedCoordinates || d.addressMode.u != info.addressMode.u || d.addressMode.v != info.addressMode.v || d.addressMode.w != info.addressMode.w ) continue;
		if ( d.mip.compareEnable != info.mip.compareEnable || d.mip.compareOp != info.mip.compareOp || d.mip.mode != info.mip.mode || d.mip.lodBias != info.mip.lodBias || d.mip.min != info.mip.min || d.mip.max != info.mip.max ) continue;
	*/
	}
	{
		auto& s = samplers.emplace_back();
		s.descriptor = info;
		s.initialize( device );
		sampler = s;
	}
RETRIEVE_RETURN:
	sampler.device = NULL;
	return sampler;
}

void ext::vulkan::Sampler::initialize( Device& device ) {
	this->device = &device;
	if ( device.enabledFeatures.samplerAnisotropy == VK_FALSE ) {
		descriptor.anisotropy.enabled = VK_FALSE;
	}
	{
		VkSamplerCreateInfo samplerCreateInfo = {};
		samplerCreateInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
		samplerCreateInfo.minFilter = descriptor.filter.min;
		samplerCreateInfo.magFilter = descriptor.filter.mag;
		samplerCreateInfo.borderColor = descriptor.filter.borderColor;
		samplerCreateInfo.addressModeU = descriptor.addressMode.u;
		samplerCreateInfo.addressModeV = descriptor.addressMode.v;
		samplerCreateInfo.addressModeW = descriptor.addressMode.w;
		samplerCreateInfo.unnormalizedCoordinates = descriptor.addressMode.unnormalizedCoordinates;

		samplerCreateInfo.mipmapMode = descriptor.mip.mode;
		samplerCreateInfo.mipLodBias = descriptor.mip.lodBias;
		samplerCreateInfo.compareEnable = descriptor.mip.compareEnable;
		samplerCreateInfo.compareOp = descriptor.mip.compareOp;
		samplerCreateInfo.minLod = descriptor.mip.min;
		samplerCreateInfo.maxLod = descriptor.mip.max;

		samplerCreateInfo.anisotropyEnable = descriptor.anisotropy.enabled;
		samplerCreateInfo.maxAnisotropy = descriptor.anisotropy.max;

		VkSamplerReductionModeCreateInfoEXT createInfoReduction{};
		if ( descriptor.reduction.enabled ) {
			createInfoReduction.sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO_EXT;
			createInfoReduction.reductionMode = descriptor.reduction.mode;
			samplerCreateInfo.pNext = &createInfoReduction;
		}

		VK_CHECK_RESULT(vkCreateSampler(device.logicalDevice, &samplerCreateInfo, nullptr, &sampler));
		VK_REGISTER_HANDLE( sampler );
	}
	{
		descriptor.info.sampler = sampler;
	}
}
void ext::vulkan::Sampler::destroy( bool defer ) {
	if ( !device ) return;

	if ( sampler != VK_NULL_HANDLE ) {
		vkDestroySampler(device->logicalDevice, sampler, nullptr);
		VK_UNREGISTER_HANDLE( sampler );
		ext::vulkan::textureTable().forgetSampler( sampler );
		sampler = VK_NULL_HANDLE;
	}
}

void ext::vulkan::Texture::initialize( Device& device, size_t width, size_t height, size_t depth, size_t layers ) {
	this->device = &device;
	this->width = width;
	this->height = height;
	this->depth = depth;
	this->layers = layers;

	// implicitly set type (a 3D texture of one slice stays 3D: a bake of one lightmap)
	if ( this->type == ext::vulkan::enums::Image::TYPE_3D && depth == 1 ) {
		this->viewType = ext::vulkan::enums::Image::VIEW_TYPE_3D;
	} else if ( width > 1 && height == 1 && depth == 1 ) {
		this->type = ext::vulkan::enums::Image::TYPE_1D;
		this->viewType = layers == 1 ? ext::vulkan::enums::Image::VIEW_TYPE_1D : ext::vulkan::enums::Image::VIEW_TYPE_1D_ARRAY;
	} else if ( depth == 1 ) {
		this->type = ext::vulkan::enums::Image::TYPE_2D;
		this->viewType = layers == 1 ? ext::vulkan::enums::Image::VIEW_TYPE_2D : ext::vulkan::enums::Image::VIEW_TYPE_2D_ARRAY;
		if ( layers == 6 ) this->viewType = ext::vulkan::enums::Image::VIEW_TYPE_CUBE;
	} else {
		this->type = ext::vulkan::enums::Image::TYPE_3D;
		this->viewType = layers == 6 ? ext::vulkan::enums::Image::VIEW_TYPE_CUBE_ARRAY : ext::vulkan::enums::Image::VIEW_TYPE_3D;
	}

	// de-alias
	if ( this->aliased ) {
		this->aliased = false;
		this->image = {};
		this->view = {};
	}
/*
	if ( width > 1 && height > 1 && depth > 1 ) {
		this->type = ext::vulkan::enums::Image::TYPE_3D;
	} else if ( (width == 1 && height > 1 && depth > 1) || (width > 1 && height == 1 && depth > 1) || (width > 1 && height > 1 && depth == 1) ) {
		this->type = ext::vulkan::enums::Image::TYPE_2D;
	} else if ( (width > 1 && height == 1 && depth == 1) || (width == 1 && height > 1 && depth == 1) || (width == 1 && height == 1 && depth > 1) ) {
		this->type = ext::vulkan::enums::Image::TYPE_1D;
	}
*/
/*
	if ( layers > 1 ) {
		if ( viewType == ext::vulkan::enums::Image::VIEW_TYPE_1D ) viewType = ext::vulkan::enums::Image::VIEW_TYPE_1D_ARRAY;
		if ( viewType == ext::vulkan::enums::Image::VIEW_TYPE_2D ) viewType = ext::vulkan::enums::Image::VIEW_TYPE_2D_ARRAY;
		if ( viewType == ext::vulkan::enums::Image::VIEW_TYPE_CUBE ) viewType = ext::vulkan::enums::Image::VIEW_TYPE_CUBE_ARRAY;
	}
*/
}
void ext::vulkan::Texture::initialize( Device& device, VkImageViewType viewType, size_t width, size_t height, size_t depth, size_t layers ) {
	this->initialize( device, width, height, depth, layers );
	this->viewType = viewType;
	switch ( viewType ) {
		case ext::vulkan::enums::Image::VIEW_TYPE_1D:
		case ext::vulkan::enums::Image::VIEW_TYPE_1D_ARRAY:
			type = ext::vulkan::enums::Image::TYPE_1D;
		break;
		case ext::vulkan::enums::Image::VIEW_TYPE_2D:
		case ext::vulkan::enums::Image::VIEW_TYPE_CUBE:
		case ext::vulkan::enums::Image::VIEW_TYPE_2D_ARRAY:
		case ext::vulkan::enums::Image::VIEW_TYPE_CUBE_ARRAY: 
			type = ext::vulkan::enums::Image::TYPE_2D;
		break;
		case ext::vulkan::enums::Image::VIEW_TYPE_3D:
			type = ext::vulkan::enums::Image::TYPE_3D;
		break;
	}
}
void ext::vulkan::Texture::updateDescriptors() {
	descriptor.sampler = sampler.sampler;
	descriptor.imageView = view;
	descriptor.imageLayout = layout;
}
bool ext::vulkan::Texture::generated() const {
	return view != VK_NULL_HANDLE;
}
void ext::vulkan::Texture::destroy( bool defer ) {
	if ( !device || !device->logicalDevice || aliased ) return; // device->logicalDevice should never be null, but it happens, somehow

	if ( defer ) {
		ext::vulkan::mutex.lock();
		device->transient.textures.emplace_back(*this);
		ext::vulkan::mutex.unlock();
		// what was handed over is the queue's to free, a texture destroyed twice (a storage on its way out) would hand over the same image twice
		image = VK_NULL_HANDLE; view = VK_NULL_HANDLE; deviceMemory = VK_NULL_HANDLE; allocation = VK_NULL_HANDLE;
		return;
	}

	if ( view != VK_NULL_HANDLE ) {
		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE( view );
		ext::vulkan::textureTable().forgetView( view );
		view = VK_NULL_HANDLE;
	}
	if ( image != VK_NULL_HANDLE ) {
//		vkDestroyImage(device->logicalDevice, image, nullptr);
		vmaDestroyImage( allocator, image, allocation );
		VK_UNREGISTER_HANDLE( image );
		image = VK_NULL_HANDLE;
	}
	if ( deviceMemory != VK_NULL_HANDLE ) {
//		vkFreeMemory(device->logicalDevice, deviceMemory, nullptr);
		deviceMemory = VK_NULL_HANDLE;
	}
	if ( sampler.device ) sampler.destroy();
}
void ext::vulkan::Texture::setImageLayout(
	VkCommandBuffer cmdbuffer,
	VkImage image,
	VkImageLayout oldImageLayout,
	VkImageLayout newImageLayout,
	VkImageSubresourceRange subresourceRange
) {
	// Create an image barrier object
	VkImageMemoryBarrier imageMemoryBarrier = ext::vulkan::initializers::imageMemoryBarrier();
	imageMemoryBarrier.oldLayout = oldImageLayout;
	imageMemoryBarrier.newLayout = newImageLayout;
	imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageMemoryBarrier.image = image;
	imageMemoryBarrier.subresourceRange = subresourceRange;

	VkPipelineStageFlags srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	VkPipelineStageFlags dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

	// Source layouts (old)
	// Source access mask controls actions that have to be finished on the old layout
	// before it will be transitioned to the new layout
	switch ( oldImageLayout ) {
		case VK_IMAGE_LAYOUT_UNDEFINED:
			// Image layout is undefined (or does not matter)
			// Only valid as initial layout
			// No flags required, listed only for completeness
			imageMemoryBarrier.srcAccessMask = 0;
		break;
		case VK_IMAGE_LAYOUT_PREINITIALIZED:
			// Image is preinitialized
			// Only valid as initial layout for linear images, preserves memory contents
			// Make sure host writes have been finished
			// HOST accesses only pair with the HOST stage, not ALL_COMMANDS
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
			srcStageMask = VK_PIPELINE_STAGE_HOST_BIT;
		break;
		case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
			// Image is a color attachment
			// Make sure any writes to the color buffer have been finished
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
			// Image is a depth/stencil attachment
			// Make sure any writes to the depth/stencil buffer have been finished
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
			// Image is a transfer source 
			// Make sure any reads from the image have been finished
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		break;
		case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
			// Image is a transfer destination
			// Make sure any writes to the image have been finished
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
			// Image is read by a shader
			// Make sure any shader reads from the image have been finished
			imageMemoryBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
		break;
		default:
			// Other source layouts aren't handled (yet)
		break;
	}

	// Target layouts (new)
	// Destination access mask controls the dependency for the new image layout
	switch ( newImageLayout ) {
		case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
			// Image will be used as a transfer destination
			// Make sure any writes to the image have been finished
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
			// Image will be used as a transfer source
			// Make sure any reads from the image have been finished
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		break;
		case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
			// Image will be used as a color attachment
			// Make sure any writes to the color buffer have been finished
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
			// Image layout will be used as a depth/stencil attachment
			// Make sure any writes to depth/stencil buffer have been finished (a pass that loads it reads it first)
			imageMemoryBarrier.dstAccessMask = imageMemoryBarrier.dstAccessMask | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		break;
		case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
			// Image will be read in a shader (sampler, input attachment)
			// Make sure any writes to the image have been finished
			// Host never writes these GPU-only images directly (uploads go through a staging buffer + transfer), and HOST_WRITE is not supported by the ALL_COMMANDS stage anyway
			if (imageMemoryBarrier.srcAccessMask == 0) {
				imageMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
			}
			imageMemoryBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		break;
		default:
			// Other source layouts aren't handled (yet)
		break;
	}

	 if ( oldImageLayout == VK_IMAGE_LAYOUT_UNDEFINED && newImageLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL ) {
		imageMemoryBarrier.srcAccessMask = 0;
		imageMemoryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

		srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
		dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
	} else if ( oldImageLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newImageLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ) {
		imageMemoryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		imageMemoryBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

		srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
		dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	}
	// Put barrier inside setup command buffer
	vkCmdPipelineBarrier(
		cmdbuffer,
		srcStageMask, dstStageMask,
		0,
		0, nullptr,
		0, nullptr,
		1, &imageMemoryBarrier
	);
}
void ext::vulkan::Texture::setImageLayout(
	VkCommandBuffer cmdbuffer,
	VkImage image,
	VkImageAspectFlags aspectMask,
	VkImageLayout oldImageLayout,
	VkImageLayout newImageLayout,
	uint32_t mipLevels
) {
	VkImageSubresourceRange subresourceRange = {};
	subresourceRange.aspectMask = aspectMask;
	subresourceRange.baseMipLevel = 0;
	subresourceRange.levelCount = mipLevels;
	subresourceRange.layerCount = 1;
	setImageLayout(cmdbuffer, image, oldImageLayout, newImageLayout, subresourceRange);
}
void ext::vulkan::Texture::loadFromFile(
	const limen::stl::string& filename, 
	limen::renderer::enums::Format::type_t neutralFormat,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	return loadFromFile( filename, ext::vulkan::device, format, usage, layout, flags );
}
void ext::vulkan::Texture::loadFromFile(
	const limen::stl::string& filename, 
	Device& device,
	limen::renderer::enums::Format::type_t neutralFormat,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	pod::Image image;
	limen::image::open( image, filename );
	return loadFromImage( image, device, format, usage, layout, flags );
}
void ext::vulkan::Texture::loadFromImage(
	const pod::Image& image,
	limen::renderer::enums::Format::type_t neutralFormat,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	return loadFromImage( image, ext::vulkan::device, format, usage, layout, flags );
}
void ext::vulkan::Texture::loadFromImage(
	const pod::Image& image,
	Device& device,
	limen::renderer::enums::Format::type_t neutralFormat,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	// an image of a layout with no format here: a 1x1 in its place, said
	bool unsupported = false;
	// for some reason this causes everything to get washed out
	switch ( image.channels ) {
		// R
		case 1:
			switch ( image.bpp ) {
				case 8:  format = srgb ? VK_FORMAT_R8_SRGB : VK_FORMAT_R8_UNORM; break;
				case 16: format = VK_FORMAT_R16_SFLOAT; break;
				case 32: format = VK_FORMAT_R32_SFLOAT; break;
				default: unsupported = true; break;
			}
		break;
		// RG
		case 2:
			switch ( image.bpp ) {
				case 16: format = srgb ? VK_FORMAT_R8G8_SRGB : VK_FORMAT_R8G8_UNORM; break;
				case 32: format = VK_FORMAT_R16G16_SFLOAT; break;
				case 64: format = VK_FORMAT_R32G32_SFLOAT; break;
				default: unsupported = true; break;
			}
		break;
		// RGB
		case 3:
			switch ( image.bpp ) {
				case 24: format = srgb ? VK_FORMAT_R8G8B8_SRGB : VK_FORMAT_R8G8B8_UNORM; break;
				case 48: format = VK_FORMAT_R16G16B16_SFLOAT; break;
				case 96: format = VK_FORMAT_R32G32B32_SFLOAT; break;
				default: unsupported = true; break;
			}
		break;
		// RGBA
		case 4:
			switch ( image.bpp ) {
				case 16:  format = VK_FORMAT_R4G4B4A4_UNORM_PACK16; break; // (as GL has it)
				case 32:  format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM; break;
				case 64:  format = VK_FORMAT_R16G16B16A16_SFLOAT; break; // 16-bit HDR
				case 128: format = VK_FORMAT_R32G32B32A32_SFLOAT; break; // 32-bit HDR
				default: unsupported = true; break;
			}
		break;
		default:
			unsupported = true;
		break;
	}

	if ( unsupported ) {
		LIMEN_MSG_ERROR( "Vulkan: {}: an image of {} channels at {} bits a pixel has no format: a 1x1 in its place", image.filename, image.channels, image.bpp );
		static const uint8_t placeholder[4] = { 255, 0, 255, 255 };
		this->fromBuffers( (void*) placeholder, sizeof( placeholder ), VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1, device, usage, layout, flags );
		return;
	}
	this->fromBuffers( 
		(void*) image.pixels.data(),
		image.pixels.size(),
		format,
		image.size.x,
		image.size.y,
		MAX(this->depth, 1),
		MAX(this->layers, 1),
		device,
		usage,
		layout,
		flags
	);
}

void ext::vulkan::Texture::fromBuffers(
	void* buffer,
	VkDeviceSize bufferSize,
	limen::renderer::enums::Format::type_t neutralFormat,
	uint32_t texWidth,
	uint32_t texHeight,
	uint32_t texDepth,
	uint32_t layers,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	return this->fromBuffers( buffer, bufferSize, format, texWidth, texHeight, texDepth, layers, ext::vulkan::device, usage, layout, flags );
}


void ext::vulkan::Texture::fromBuffers(
	void* data,
	VkDeviceSize bufferSize,
	limen::renderer::enums::Format::type_t neutralFormat,
	uint32_t texWidth,
	uint32_t texHeight,
	uint32_t texDepth,
	uint32_t layers,
	Device& device,
	VkImageUsageFlags usage,
	VkImageLayout layout,
	VkImageCreateFlags flags
) {
	VkFormat format = (VkFormat) neutralFormat;
	this->initialize( device, texWidth, texHeight, texDepth, layers );
	this->usage = usage;
	this->layout = VK_IMAGE_LAYOUT_UNDEFINED;
	this->flags = flags;

	if ( this->mips == 0 ) {
		this->mips = 1;
	} else {
		this->mips = limen::vector::mips( pod::Vector3ui{ texWidth, texHeight, texDepth } );
		// cringe override for 3D textures that explicitly request mipmapping
		if ( texDepth <= 1 ) {
			VkFormatProperties formatProperties;
			vkGetPhysicalDeviceFormatProperties(device.physicalDevice, format, &formatProperties);
			if (!(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
				this->mips = 1;
			//	VK_VALIDATION_MESSAGE("Texture image format {} does not support linear blitting", format);
			}
		}
	}

	limen::stl::vector<uint32_t> queueFamilyIndices = {};
	if ( std::find( queueFamilyIndices.begin(), queueFamilyIndices.end(), device.queueFamilyIndices.graphics ) == queueFamilyIndices.end() ) queueFamilyIndices.emplace_back(device.queueFamilyIndices.graphics);
	if ( std::find( queueFamilyIndices.begin(), queueFamilyIndices.end(), device.queueFamilyIndices.present ) == queueFamilyIndices.end() ) queueFamilyIndices.emplace_back(device.queueFamilyIndices.present);
	if ( std::find( queueFamilyIndices.begin(), queueFamilyIndices.end(), device.queueFamilyIndices.compute ) == queueFamilyIndices.end() ) queueFamilyIndices.emplace_back(device.queueFamilyIndices.compute);
	if ( std::find( queueFamilyIndices.begin(), queueFamilyIndices.end(), device.queueFamilyIndices.transfer ) == queueFamilyIndices.end() ) queueFamilyIndices.emplace_back(device.queueFamilyIndices.transfer);

	bool exclusive = true; // device.queueFamilyIndices.graphics == 0 && device.queueFamilyIndices.present == 0 && device.queueFamilyIndices.compute == 0 && device.queueFamilyIndices.transfer == 0;
	// Create optimal tiled target image
	VkImageCreateInfo imageCreateInfo = ext::vulkan::initializers::imageCreateInfo();
	imageCreateInfo.imageType = this->type;
	imageCreateInfo.format = this->format = format;
	imageCreateInfo.mipLevels = this->mips;
	imageCreateInfo.arrayLayers = this->layers;
	imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageCreateInfo.queueFamilyIndexCount = queueFamilyIndices.size();
	imageCreateInfo.pQueueFamilyIndices = queueFamilyIndices.data();
//	imageCreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	imageCreateInfo.sharingMode = exclusive ? VK_SHARING_MODE_EXCLUSIVE : VK_SHARING_MODE_CONCURRENT;
	imageCreateInfo.initialLayout = this->layout;
	imageCreateInfo.extent = { width, height, depth };
	imageCreateInfo.usage = this->usage;
	imageCreateInfo.flags = this->flags;
	// Ensure that the TRANSFER_SRC bit is set for mip creation
	if ( this->mips > 1 && !(imageCreateInfo.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) {
		imageCreateInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	}
	// Ensure that the TRANSFER_DST bit is set for staging
	if (!(imageCreateInfo.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		imageCreateInfo.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	}
	// Ensure cube maps get the compat flag bit
	if ( this->viewType == ext::vulkan::enums::Image::VIEW_TYPE_CUBE || this->viewType == ext::vulkan::enums::Image::VIEW_TYPE_CUBE_ARRAY ) {
		imageCreateInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
	}

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	VK_CHECK_RESULT(vmaCreateImage(allocator, &imageCreateInfo, &allocInfo, &image, &allocation, &allocationInfo));
	VK_REGISTER_HANDLE( image );
	deviceMemory = allocationInfo.deviceMemory;

	// Create sampler
	sampler.descriptor.mip.min = 0;
	sampler.descriptor.mip.max = static_cast<float>(this->mips);
	// sampler.initialize( device );
	::enforceFilterFromFormat( sampler.descriptor, format );
	sampler = ext::vulkan::Sampler::retrieve( sampler.descriptor );

	// Create image view	
	VkImageViewCreateInfo viewCreateInfo = {};
	viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewCreateInfo.pNext = NULL;
	viewCreateInfo.viewType = viewType;
	viewCreateInfo.format = format;
	viewCreateInfo.components = viewComponentMapping;
	viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewCreateInfo.subresourceRange.baseMipLevel = 0;
	viewCreateInfo.subresourceRange.layerCount = this->layers;
	viewCreateInfo.subresourceRange.levelCount = this->mips;
	viewCreateInfo.image = image;

	VK_CHECK_RESULT(vkCreateImageView(device.logicalDevice, &viewCreateInfo, nullptr, &view));
	VK_REGISTER_HANDLE( view );

	{
		auto commandBuffer = device.fetchCommandBuffer(ext::vulkan::QueueEnum::GRAPHICS);
		device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
		ext::vulkan::Texture::setImageLayout( commandBuffer, image, VK_IMAGE_LAYOUT_UNDEFINED, (this->layout = layout), viewCreateInfo.subresourceRange );
		device.flushCommandBuffer(commandBuffer);
	}

	if ( data && bufferSize ) {
		uint8_t* layerPointer = (uint8_t*) data;
		VkDeviceSize layerSize = bufferSize / this->layers;
		for ( size_t layer = 0; layer < this->layers; ++layer ) {
			this->update( (void*) layerPointer, layerSize, layout, layer );
			layerPointer += layerSize;
		}
	}
/*
	else {
		// Create image view
		VkImageSubresourceRange subresourceRange = {};
		subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		subresourceRange.baseMipLevel = 0;
		subresourceRange.baseArrayLayer = 0;
		subresourceRange.levelCount = this->mips;
		subresourceRange.layerCount = this->layers;

		auto commandBuffer = device.fetchCommandBuffer(QueueEnum::GRAPHICS);
		setImageLayout(
			commandBuffer,
			image,
			this->layout,
			layout,
			subresourceRange
		);
		device.flushCommandBuffer(commandBuffer, QueueEnum::GRAPHICS, true);

		this->layout = layout;
	}
*/

	this->updateDescriptors();
}

void ext::vulkan::Texture::asRenderTarget( Device& device, uint32_t width, uint32_t height, limen::renderer::enums::Format::type_t neutralFormat ) {
	VkFormat format = (VkFormat) neutralFormat;
	// Prepare blit target texture
	this->initialize( device, width, height );
	
	// Get device properties for the requested texture format
	VkFormatProperties formatProperties;
	vkGetPhysicalDeviceFormatProperties(device.physicalDevice, format, &formatProperties);
	// Check if requested image format supports image storage operations
	assert(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);

	VkImageCreateInfo imageCreateInfo = ext::vulkan::initializers::imageCreateInfo();
	imageCreateInfo.imageType = type;
	imageCreateInfo.format = format;
	imageCreateInfo.extent = { width, height, depth };
	imageCreateInfo.mipLevels = this->mips = 1;
	imageCreateInfo.arrayLayers = 1;
	imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	// Image will be sampled in the fragment shader and used as storage target in the compute shader
	imageCreateInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
	imageCreateInfo.flags = 0;

	VkMemoryAllocateInfo memAllocInfo = ext::vulkan::initializers::memoryAllocateInfo();
	VkMemoryRequirements memReqs;

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	VK_CHECK_RESULT(vmaCreateImage(allocator, &imageCreateInfo, &allocInfo, &image, &allocation, &allocationInfo));
	VK_REGISTER_HANDLE( image );
	deviceMemory = allocationInfo.deviceMemory;

	auto commandBuffer = device.fetchCommandBuffer(QueueEnum::GRAPHICS);

	layout = VK_IMAGE_LAYOUT_GENERAL;
	setImageLayout(
		commandBuffer, 
		image,
		VK_IMAGE_ASPECT_COLOR_BIT, 
		VK_IMAGE_LAYOUT_UNDEFINED,
		layout,
		this->mips
	);

	device.flushCommandBuffer(commandBuffer);

	// Create sampler
	// sampler.initialize( device );
	::enforceFilterFromFormat( sampler.descriptor, format );
	sampler = ext::vulkan::Sampler::retrieve( sampler.descriptor );

	// Create image view
	VkImageViewCreateInfo viewCreateInfo = ext::vulkan::initializers::imageViewCreateInfo();
	viewCreateInfo.viewType = viewType;
	viewCreateInfo.format = format;
	viewCreateInfo.components = viewComponentMapping;
	viewCreateInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	viewCreateInfo.image = image;
	VK_CHECK_RESULT(vkCreateImageView(device, &viewCreateInfo, nullptr, &view));
	VK_REGISTER_HANDLE( view );

	// Initialize a descriptor for later use
	this->updateDescriptors();
}
ext::vulkan::Texture ext::vulkan::Texture::alias() const {
	ext::vulkan::Texture texture;
	texture.aliasTexture(*this);
	return texture;
}
void ext::vulkan::Texture::aliasTexture( const Texture& texture ) {
	*this = {
		.device = texture.device,
		.aliased = true,

		.image = texture.image,
		.view = texture.view,
		.type = texture.type,
	 	.viewType = texture.viewType,
		.layout = texture.layout,
		.deviceMemory = texture.deviceMemory, 
		.descriptor = texture.descriptor, 
		.format = texture.format,
		
		.sampler = texture.sampler,

		.allocation = texture.allocation,
		.allocationInfo = texture.allocationInfo,

		.width = texture.width,
		.height = texture.height,
		.depth = texture.depth,
		.layers = texture.layers,
		.mips = texture.mips,
	};

	sampler.device = nullptr;

	this->updateDescriptors();
}
VkImageLayout ext::vulkan::Texture::remapRenderpassLayout( VkImageLayout layout ) {
	switch ( layout ) {
		case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL: return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	}
	return layout;
}
void ext::vulkan::Texture::aliasAttachment( const RenderTarget::Attachment& attachment, bool createSampler ) {
	device = &ext::vulkan::device;
	aliased = true;
	image = attachment.image;
	type = ext::vulkan::enums::Image::TYPE_2D;
	viewType = attachment.views.size() == 6 ? ext::vulkan::enums::Image::VIEW_TYPE_CUBE : ext::vulkan::enums::Image::VIEW_TYPE_2D;
	view = attachment.view;
	layout = ext::vulkan::Texture::remapRenderpassLayout( attachment.descriptor.layout );
	usage = attachment.descriptor.usage;
	deviceMemory = attachment.mem;
	format = attachment.descriptor.format;
	width = attachment.descriptor.width;
	height = attachment.descriptor.height;
	mips = attachment.descriptor.mips;

	// Create sampler
	if ( createSampler ) {
		// sampler.initialize( ext::vulkan::device );
		sampler.descriptor.mip.min = 0;
		sampler.descriptor.mip.max = static_cast<float>(this->mips);
		::enforceFilterFromFormat( sampler.descriptor, format );
		sampler = ext::vulkan::Sampler::retrieve( sampler.descriptor );
	}
	
	this->updateDescriptors();
}
void ext::vulkan::Texture::aliasAttachment( const RenderTarget::Attachment& attachment, size_t layer, bool createSampler ) {
	device = &ext::vulkan::device;
	aliased = true;
	image = attachment.image;
	type = ext::vulkan::enums::Image::TYPE_2D;
	viewType = ext::vulkan::enums::Image::VIEW_TYPE_2D;
	view = attachment.views[layer];
	layout = ext::vulkan::Texture::remapRenderpassLayout( attachment.descriptor.layout );
	deviceMemory = attachment.mem;
	format = attachment.descriptor.format;
	mips = attachment.descriptor.mips;

	// Create sampler
	if ( createSampler ) {
		// sampler.initialize( ext::vulkan::device );
		sampler.descriptor.mip.min = 0;
		sampler.descriptor.mip.max = static_cast<float>(this->mips);
		::enforceFilterFromFormat( sampler.descriptor, format );
		sampler = ext::vulkan::Sampler::retrieve( sampler.descriptor );
	}
	
	this->updateDescriptors();
}

void ext::vulkan::Texture::update( pod::Image& image, VkImageLayout targetImageLayout, uint32_t layer ) {
	if ( width != image.size[0] || height != image.size[1] ) return;
	return this->update( (void*) image.pixels.data(), image.pixels.size(), layer );
}
void ext::vulkan::Texture::update( void* data, VkDeviceSize bufferSize, VkImageLayout targetImageLayout, uint32_t layer ) {
	// Update descriptor image info member that can be used for setting up descriptor sets

	auto& device = *this->device;

	if ( targetImageLayout == VK_IMAGE_LAYOUT_UNDEFINED ) {
		targetImageLayout = this->layout;
	}

	// Create image view
	VkImageSubresourceRange subresourceRange = {};
	subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	subresourceRange.baseMipLevel = 0;
	subresourceRange.baseArrayLayer = layer;
	subresourceRange.levelCount = this->mips;
	subresourceRange.layerCount = 1;

	VkBufferImageCopy bufferCopyRegion = {};
	bufferCopyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	bufferCopyRegion.imageSubresource.mipLevel = 0;
	bufferCopyRegion.imageSubresource.baseArrayLayer = layer;
	bufferCopyRegion.imageSubresource.layerCount = 1;
	bufferCopyRegion.imageExtent.width = width;
	bufferCopyRegion.imageExtent.height = height;
	bufferCopyRegion.imageExtent.depth = depth;
	bufferCopyRegion.bufferOffset = 0;
	//
	Buffer staging = device.fetchTransientBuffer(
		data,
		bufferSize,
		VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
	);
	if ( !staging.buffer ) return; // (no pixels, or no memory for them: said)

	// Use a separate command buffer for texture loading
	auto commandBuffer = device.fetchCommandBuffer(QueueEnum::GRAPHICS);

	// Image barrier for optimal image (target)
	// Optimal image will be used as destination for the copy
	setImageLayout(
		commandBuffer,
		image,
		layout,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		subresourceRange
	);
	// Copy mip levels from staging buffer
	device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyBuffer" );
	vkCmdCopyBufferToImage(
		commandBuffer,
		staging.buffer,
		image,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		1,
		&bufferCopyRegion
	);
	if ( this->mips > 1 ) this->generateMipmaps(commandBuffer.handle, layer);
	setImageLayout(
		commandBuffer,
		image,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		targetImageLayout,
		subresourceRange
	);
	
	device.flushCommandBuffer(commandBuffer);
	
	this->layout = targetImageLayout;

	this->updateDescriptors();
}
void ext::vulkan::Texture::updateRegion( const void* data, VkDeviceSize bufferSize, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t layer ) {
	if ( w == 0 || h == 0 || x + w > width || y + h > height ) return;
	auto& device = *this->device;

	VkImageSubresourceRange subresourceRange = {};
	subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	subresourceRange.baseMipLevel = 0;
	subresourceRange.baseArrayLayer = layer;
	subresourceRange.levelCount = this->mips;
	subresourceRange.layerCount = 1;

	VkBufferImageCopy bufferCopyRegion = {};
	bufferCopyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	bufferCopyRegion.imageSubresource.mipLevel = 0;
	bufferCopyRegion.imageSubresource.baseArrayLayer = layer;
	bufferCopyRegion.imageSubresource.layerCount = 1;
	bufferCopyRegion.imageOffset = { (int32_t) x, (int32_t) y, 0 };
	bufferCopyRegion.imageExtent = { w, h, 1 };
	bufferCopyRegion.bufferOffset = 0;

	Buffer staging = device.fetchTransientBuffer( (void*) data, bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
	if ( !staging.buffer ) return;
	auto commandBuffer = device.fetchCommandBuffer(QueueEnum::GRAPHICS);

	const VkImageLayout targetImageLayout = this->layout;
	setImageLayout( commandBuffer, image, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, subresourceRange );
	vkCmdCopyBufferToImage( commandBuffer, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bufferCopyRegion );
	if ( this->mips > 1 ) this->generateMipmaps( commandBuffer.handle, layer );
	setImageLayout( commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, targetImageLayout, subresourceRange );
	device.flushCommandBuffer( commandBuffer );

	this->layout = targetImageLayout;
	this->updateDescriptors();
}
void ext::vulkan::Texture::generateMipmaps( VkCommandBuffer commandBuffer, uint32_t layer ) {
	auto& device = *this->device;

	if ( this->mips <= 1 ) return;

	bool blitting = true;
	VkFormatProperties formatProperties;
	vkGetPhysicalDeviceFormatProperties(device.physicalDevice, format, &formatProperties);
	if (!(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
		LIMEN_MSG_ERROR("Texture image format does not support linear blitting: {}", format);
		blitting = false;
	}

	bool isDepth = formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
	switch ( format ) {
		case ext::vulkan::enums::Format::D16_UNORM:
		case ext::vulkan::enums::Format::D32_SFLOAT:
		case ext::vulkan::enums::Format::D16_UNORM_S8_UINT:
		case ext::vulkan::enums::Format::D24_UNORM_S8_UINT:
		case ext::vulkan::enums::Format::D32_SFLOAT_S8_UINT:
			isDepth = true;
		break;
	}
	auto aspectMask = isDepth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	auto filter = isDepth ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;

	// base layer barrier
	VkImageMemoryBarrier barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barrier.image = image;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.subresourceRange.aspectMask = aspectMask;
	barrier.subresourceRange.baseArrayLayer = layer;
	barrier.subresourceRange.layerCount = 1;
	barrier.subresourceRange.levelCount = 1;

	int32_t mipWidth = width;
	int32_t mipHeight = height;
	int32_t mipDepth = MAX(1, depth);
	for ( size_t i = 1; i < this->mips; ++i ) {
		// transition previous layer to read from it
		barrier.subresourceRange.baseMipLevel = i - 1;
		barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		vkCmdPipelineBarrier(commandBuffer,
			VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
			0, nullptr,
			0, nullptr,
			1, &barrier
		);

		if ( blitting ) {
			// blit to current mip layer
			VkImageBlit blit{};
			blit.srcOffsets[0] = { 0, 0, 0 };
			blit.srcOffsets[1] = { mipWidth, mipHeight, mipDepth };
			blit.srcSubresource.aspectMask = aspectMask;
			blit.srcSubresource.mipLevel = i - 1;
			blit.srcSubresource.baseArrayLayer = layer;
			blit.srcSubresource.layerCount = 1;
			blit.dstOffsets[0] = { 0, 0, 0 };
			blit.dstOffsets[1] = { mipWidth > 1 ? mipWidth / 2 : 1, mipHeight > 1 ? mipHeight / 2 : 1, mipDepth > 1 ? mipDepth / 2 : 1 };
			blit.dstSubresource.aspectMask = aspectMask;
			blit.dstSubresource.mipLevel = i;
			blit.dstSubresource.baseArrayLayer = layer;
			blit.dstSubresource.layerCount = 1;

			device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "blitImage" );
			vkCmdBlitImage(
				commandBuffer,
				image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				1, &blit,
				filter
			);
		} else {
			LIMEN_MSG_ERROR("mipmapping not supported without blitting");
		}

		// transition previous layer back
		barrier.subresourceRange.baseMipLevel = i - 1;
		barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		vkCmdPipelineBarrier(commandBuffer,
			VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
			0, nullptr,
			0, nullptr,
			1, &barrier
		);

		if (mipWidth > 1) mipWidth /= 2;
		if (mipHeight > 1) mipHeight /= 2;
		if (mipDepth > 1) mipDepth /= 2;
	}
}

pod::Image ext::vulkan::Texture2D::screenshot( uint32_t layerID ) {
	pod::Image image;
	if ( !device ) {
		LIMEN_MSG_DEBUG_IN(Render, "no device attached");
		return image;
	}
	if ( !this->image || !this->width || !this->height ) return image;
	if ( !readback::usable(device->physicalDevice, this->format) ) {
		LIMEN_MSG_WARNING("screenshot: texture format {} cannot be staged for readback", (uint32_t)this->format);
		return image;
	}
	if ( !(this->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ) { // the copy reads nothing, and RADV is the generous one here
		LIMEN_MSG_WARNING("screenshot: a {}x{} texture was not created with TRANSFER_SRC usage", this->width, this->height);
		return image;
	}

	VkImage temporary;
	VkImageCreateInfo imageCreateInfo;
	readback::linearDst(imageCreateInfo, this->format, this->width, this->height); // in-format copy, linear + GENERAL

	VmaAllocation allocation;
	VmaAllocationInfo allocationInfo;
	VmaAllocationCreateInfo allocationCreateInfo = {};
	allocationCreateInfo.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
	if ( vmaCreateImage(allocator, &imageCreateInfo, &allocationCreateInfo, &temporary, &allocation, &allocationInfo) != VK_SUCCESS ) { // a screenshot must not kill the session
		LIMEN_MSG_WARNING("screenshot: readback image failed to create at {}x{} format {}", this->width, this->height, (uint32_t)this->format);
		return image;
	}
	VK_REGISTER_HANDLE( temporary );

	auto commandBuffer = device->fetchCommandBuffer(QueueEnum::GRAPHICS, true); // waits on flush

	// textures are written by shaders (baking and raytracing write them as storage), not by a renderpass
	VkImageMemoryBarrier staging, source;
	readback::subresource(staging, temporary, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
	readback::subresource(source, this->image, descriptor.imageLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, layerID);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &staging );
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &source );

	VkImageCopy region{};
	region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, layerID, 1 };
	region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	region.extent = { this->width, this->height, 1 };

	device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyImage" );
	vkCmdCopyImage( commandBuffer, this->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, temporary, VK_IMAGE_LAYOUT_GENERAL, 1, &region );

	readback::subresource(staging, temporary, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 0, NULL, 1, &staging );
	readback::subresource(source, this->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, descriptor.imageLayout, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT, layerID);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &source );
	device->flushCommandBuffer(commandBuffer);

	const uint8_t* data;
	vmaMapMemory( allocator, allocation, (void**)&data );
	image = readback::toImage( device->logicalDevice, temporary, data, this->format, this->width, this->height );
	vmaUnmapMemory( allocator, allocation );
	vmaDestroyImage(allocator, temporary, allocation);
	VK_UNREGISTER_HANDLE( temporary );
	return image;
}

pod::Image ext::vulkan::Texture3D::screenshot( uint32_t layerID ) {
	pod::Image image;
	if ( !device ) {
		LIMEN_MSG_DEBUG_IN(Render, "no device attached");
		return image;
	}
	if ( !this->image || !this->width || !this->height ) return image;
	if ( !readback::usable(device->physicalDevice, this->format) ) {
		LIMEN_MSG_WARNING("screenshot: volume format {} cannot be staged for readback", (uint32_t)this->format);
		return image;
	}
	if ( !(this->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ) {
		LIMEN_MSG_WARNING("screenshot: a volume texture was not created with TRANSFER_SRC usage");
		return image;
	}
	if ( this->depth && layerID >= this->depth ) {
		LIMEN_MSG_WARNING("screenshot: volume slice {} is out of range ({})", layerID, this->depth);
		return image;
	}

	// a 3D image copies only into a 3D image, so the staging slice is a single-slice 3D linear image
	VkImage temporary;
	VkImageCreateInfo imageCreateInfo;
	readback::linearDst(imageCreateInfo, this->format, this->width, this->height, 1);

	VmaAllocation allocation;
	VmaAllocationInfo allocationInfo;
	VmaAllocationCreateInfo allocationCreateInfo = {};
	allocationCreateInfo.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
	if ( vmaCreateImage(allocator, &imageCreateInfo, &allocationCreateInfo, &temporary, &allocation, &allocationInfo) != VK_SUCCESS ) {
		LIMEN_MSG_WARNING("screenshot: volume readback image failed to create at {}x{}", this->width, this->height);
		return image;
	}
	VK_REGISTER_HANDLE( temporary );

	auto commandBuffer = device->fetchCommandBuffer(QueueEnum::GRAPHICS, true); // waits on flush

	VkImageMemoryBarrier staging, source;
	readback::subresource(staging, temporary, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
	readback::subresource(source, this->image, descriptor.imageLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &staging );
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &source );

	VkImageCopy region{};
	region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	region.srcOffset = { 0, 0, (int32_t)layerID };
	region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	region.extent = { this->width, this->height, 1 };

	device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyImage" );
	vkCmdCopyImage( commandBuffer, this->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, temporary, VK_IMAGE_LAYOUT_GENERAL, 1, &region );

	readback::subresource(staging, temporary, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 0, NULL, 1, &staging );
	readback::subresource(source, this->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, descriptor.imageLayout, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT);
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &source );
	device->flushCommandBuffer(commandBuffer);

	const uint8_t* data;
	vmaMapMemory( allocator, allocation, (void**)&data );
	image = readback::toImage( device->logicalDevice, temporary, data, this->format, this->width, this->height );
	vmaUnmapMemory( allocator, allocation );
	vmaDestroyImage(allocator, temporary, allocation);
	VK_UNREGISTER_HANDLE( temporary );
	return image;
}

ext::vulkan::Texture2D::Texture2D() {
	type = ext::vulkan::enums::Image::TYPE_2D;
	viewType = ext::vulkan::enums::Image::VIEW_TYPE_2D;
}
ext::vulkan::Texture3D::Texture3D() {
	type = ext::vulkan::enums::Image::TYPE_3D;
	viewType = ext::vulkan::enums::Image::VIEW_TYPE_3D;
}
ext::vulkan::TextureCube::TextureCube() {
	type = ext::vulkan::enums::Image::TYPE_2D;
	viewType = ext::vulkan::enums::Image::VIEW_TYPE_CUBE;
}

ext::vulkan::Texture2D ext::vulkan::Texture2D::alias() const {
	ext::vulkan::Texture2D texture;
	texture.aliasTexture(*this);
	return texture;
}
ext::vulkan::Texture3D ext::vulkan::Texture3D::alias() const {
	ext::vulkan::Texture3D texture;
	texture.aliasTexture(*this);
	return texture;
}
ext::vulkan::TextureCube ext::vulkan::TextureCube::alias() const {
	ext::vulkan::TextureCube texture;
	texture.aliasTexture(*this);
	return texture;
}

#endif