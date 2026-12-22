#pragma once

#include <limen/ext/vulkan/device.h>

namespace ext {
	namespace vulkan {
		struct LIMEN_API RenderTarget {
			struct Attachment {
				struct Descriptor {
					VkFormat format;
					VkImageLayout layout;
					VkImageUsageFlags usage;
					bool blend = false;
					uint8_t samples = 1;
					uint8_t mips = 0;
					bool screenshottable = false;
					bool aliased = false;

					uint32_t width = 0;
					uint32_t height = 0;
					uint8_t layers = 0;
				} descriptor;

				limen::stl::vector<VkImage> images;
				limen::stl::vector<VkDeviceMemory> mems;
				limen::stl::vector<VkImageView> frameViews;
				limen::stl::vector<VkImageView> framebufferViews;
				limen::stl::vector<VmaAllocation> allocations;
				limen::stl::vector<VmaAllocationInfo> allocationInfos;
				limen::stl::vector<limen::stl::vector<VkImageView>> subViews;

				VkImage image = VK_NULL_HANDLE;
				VkDeviceMemory mem = VK_NULL_HANDLE;
				VkImageView view = VK_NULL_HANDLE;
				VkImageView framebufferView = VK_NULL_HANDLE;
				limen::stl::vector<VkImageView> views;
				VmaAllocation allocation = VK_NULL_HANDLE;
				VmaAllocationInfo allocationInfo = {};
				VkPipelineColorBlendAttachmentState blendState = {};

				VkImage getImage(size_t frame = 0) const {
					return frame < images.size() ? images[frame] : image;
				}
				VkImageView getView(size_t frame = 0) const {
					return frame < frameViews.size() ? frameViews[frame] : view;
				}
				VkImageView getFramebufferView(size_t frame = 0) const {
					if (frame < framebufferViews.size() && framebufferViews[frame] != VK_NULL_HANDLE) {
						return framebufferViews[frame];
					}
					return getView(frame);
				}
			};
			limen::stl::vector<Attachment> attachments;

			struct Subpass {
				VkPipelineStageFlags stage = {};
				VkAccessFlags access = {};
				uint8_t layer = 0;
				bool autoBuildPipeline;

				limen::stl::vector<VkAttachmentReference> colors = {};
				limen::stl::vector<VkAttachmentReference> inputs = {};
				limen::stl::vector<VkAttachmentReference> resolves = {};
				VkAttachmentReference depth = {};
			};
			limen::stl::vector<Subpass> passes;

			bool initialized = false;
			Device* device = VK_NULL_HANDLE;
			VkRenderPass renderPass = VK_NULL_HANDLE;
			limen::stl::vector<VkFramebuffer> framebuffers;
			uint32_t width = 0;
			uint32_t height = 0;
			uint8_t views = 1;
			float scale = 0;

			// RAII
			void initialize( Device& device );
			void destroy();
			void addPass( VkPipelineStageFlags, VkAccessFlags, const limen::stl::vector<size_t>&, const limen::stl::vector<size_t>&, const limen::stl::vector<size_t>&, size_t, size_t = 0, bool = true );
			size_t attach( const Attachment::Descriptor& descriptor, Attachment* attachment = NULL );
			size_t aliasAttachment( const Attachment& attachment );
		};
	}
}