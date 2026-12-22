#pragma once

#include <limen/ext/vulkan/enums.h>
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/rendertarget.h>
#include <limen/utils/image/image.h>

namespace ext {
	namespace vulkan {
		struct LIMEN_API Sampler {
			Device* device = NULL;

			VkSampler sampler = VK_NULL_HANDLE;
			struct Descriptor {
				struct {
					VkFilter min = VK_FILTER_LINEAR;
					VkFilter mag = VK_FILTER_LINEAR;
					VkBorderColor borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
				} filter;
				struct {
					VkSamplerAddressMode u = VK_SAMPLER_ADDRESS_MODE_REPEAT, v = VK_SAMPLER_ADDRESS_MODE_REPEAT, w = VK_SAMPLER_ADDRESS_MODE_REPEAT;
					bool unnormalizedCoordinates = VK_FALSE;
				} addressMode;
				struct {
					bool compareEnable = VK_FALSE;
					VkCompareOp compareOp = VK_COMPARE_OP_ALWAYS;
					VkSamplerMipmapMode mode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
					float lodBias = 0.0f;
					float min = 0.0f;
					float max = 0.0f;
				} mip;
				struct {
					bool enabled = VK_TRUE;
					float max = 16.0f;
				} anisotropy;
				struct {
					bool enabled = false;
					VkSamplerReductionMode mode = {};
				} reduction;
				VkDescriptorImageInfo info;
			} descriptor = {};

			void initialize( Device& device );
			void destroy(bool defer = VK_DEFAULT_DEFER_BUFFER_DESTROY);

			static limen::stl::vector<ext::vulkan::Sampler> samplers;
			static ext::vulkan::Sampler retrieve( const Descriptor& info );
		};

		struct LIMEN_API Texture {
			static VkFormat DefaultFormat;

			Device* device = nullptr;
			bool aliased = false;

			VkImage image = VK_NULL_HANDLE;
			VkImageView view = VK_NULL_HANDLE;
			VkImageType type = enums::Image::TYPE_2D;
			VkImageViewType viewType = enums::Image::VIEW_TYPE_2D;
			VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
			VkImageUsageFlags usage = {};
			VkImageCreateFlags flags = {};
			VkDeviceMemory deviceMemory = VK_NULL_HANDLE;
			VkDescriptorImageInfo descriptor = {};
			VkFormat format = enums::Format::R8G8B8A8_UNORM;
			VkComponentMapping viewComponentMapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
			bool srgb = false;
			
			Sampler sampler = {};

			VmaAllocation allocation = {};
			VmaAllocationInfo allocationInfo = {};

			uint32_t width = 0;
			uint32_t height = 0;
			uint32_t depth = 0;
			uint32_t layers = 0;
			uint32_t mips = 1;
			// RAII
			void initialize( Device& device, size_t width, size_t height, size_t depth = 1, size_t layers = 1 );
			void initialize( Device& device, VkImageViewType, size_t width, size_t height, size_t depth = 1, size_t layers = 1 );
			void updateDescriptors();
			void destroy(bool defer = VK_DEFAULT_DEFER_BUFFER_DESTROY);
			bool generated() const;

			static VkImageLayout remapRenderpassLayout( VkImageLayout );
			static void setImageLayout(
				VkCommandBuffer cmdbuffer,
				VkImage image,
				VkImageLayout oldImageLayout,
				VkImageLayout newImageLayout,
				VkImageSubresourceRange subresourceRange
			);
			static void setImageLayout(
				VkCommandBuffer cmdbuffer,
				VkImage image,
				VkImageAspectFlags aspectMask,
				VkImageLayout oldImageLayout,
				VkImageLayout newImageLayout,
				uint32_t mipLevels
			);
			void loadFromFile(
				const limen::stl::string& filename, 
				limen::renderer::enums::Format::type_t format = DefaultFormat,
				VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT,
				VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VkImageCreateFlags flags = {}
			);
			void loadFromFile(
				const limen::stl::string& filename, 
				Device& device,
				limen::renderer::enums::Format::type_t format = DefaultFormat,
				VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT,
				VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VkImageCreateFlags flags = {}
			);
			void loadFromImage(
				const pod::Image& image,
				Device& device,
				limen::renderer::enums::Format::type_t format = DefaultFormat,
				VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT,
				VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VkImageCreateFlags flags = {}
			);
			void loadFromImage(
				const pod::Image& image,
				limen::renderer::enums::Format::type_t format = DefaultFormat,
				VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT,
				VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VkImageCreateFlags flags = {}
			);
			void fromBuffers(
				void* buffer,
				VkDeviceSize bufferSize,
				limen::renderer::enums::Format::type_t format,
				uint32_t texWidth,
				uint32_t texHeight,
				uint32_t texDepth,
				uint32_t layers,
				Device& device,
				VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT,
				VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VkImageCreateFlags flags = {}
			);
			void asRenderTarget( Device& device, uint32_t texWidth, uint32_t texHeight, limen::renderer::enums::Format::type_t format = DefaultFormat );
			
			Texture alias() const;
			void aliasTexture( const Texture& );

			void aliasAttachment( const RenderTarget::Attachment& attachment, bool = true );
			void aliasAttachment( const RenderTarget::Attachment& attachment, size_t, bool = true );
			
			void update( pod::Image& image, VkImageLayout, uint32_t layer = 1 );
			void update( void*, VkDeviceSize, VkImageLayout, uint32_t layer = 1 );
			void updateRegion( const void* data, VkDeviceSize size, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t layer = 0 );

			inline void fromBuffers( void* buffer, VkDeviceSize bufferSize, limen::renderer::enums::Format::type_t format, uint32_t texWidth, uint32_t texHeight, Device& device, VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT, VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VkImageCreateFlags flags = {} ) { return this->fromBuffers(buffer, bufferSize, format, texWidth, texHeight, 1, 1, device, usage, layout, flags); }
			inline void update( pod::Image& image, uint32_t layer = 1 ) { return this->update(image, this->layout, layer); }
			inline void update( void* data, VkDeviceSize size, uint32_t layer = 1 ) { return this->update(data, size, this->layout, layer); }
			
			void generateMipmaps(VkCommandBuffer commandBuffer, uint32_t layer = 0);

			void fromBuffers( void* buffer, VkDeviceSize bufferSize, limen::renderer::enums::Format::type_t format, uint32_t texWidth, uint32_t texHeight, uint32_t texDepth, uint32_t layers, VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT, VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VkImageCreateFlags flags = {} );
			inline void fromBuffers( void* buffer, VkDeviceSize bufferSize, limen::renderer::enums::Format::type_t format, uint32_t texWidth, uint32_t texHeight, VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT, VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VkImageCreateFlags flags = {} ) { return this->fromBuffers(buffer, bufferSize, format, texWidth, texHeight, 1, 1, usage, layout, flags); }
		};
		class LIMEN_API Texture2D : public Texture {
		public:
			static Texture2D empty;
			Texture2D();

			Texture2D alias() const;
			pod::Image screenshot( uint32_t layer = 0 );
		};
		class LIMEN_API Texture3D : public Texture {
		public:
			static Texture3D empty;
			Texture3D();
			
			Texture3D alias() const;
			pod::Image screenshot( uint32_t layer = 0 );
		};
		class LIMEN_API TextureCube : public Texture {
		public:
			static TextureCube empty;
			TextureCube();
			
			TextureCube alias() const;
		};
	}
}