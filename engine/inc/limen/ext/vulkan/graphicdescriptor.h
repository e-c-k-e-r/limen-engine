#pragma once

#include <limen/ext/vulkan/enums.h>
#include <limen/utils/mesh/mesh.h>

// how a graphic is drawn by a render mode: what its pipelines and descriptor sets are keyed by
namespace ext {
	namespace vulkan {
		struct LIMEN_API GraphicDescriptor {
			typedef size_t hash_t;
			
			limen::stl::string renderMode = "";
			limen::stl::string pipeline = "";
			hash_t material = {};

			uint32_t renderTarget = 0;
			uint32_t subpass = 0;
			uint32_t aux = 0;
			uint32_t constant = 0xFFFFFFFFu;
			
			struct {
				size_t width = 1;
				size_t height = 1;
				size_t depth = 1;
				uint32_t point = 0;
			} bind;

			struct {
				limen::Mesh::Input vertex, index, instance, indirect;
				size_t bufferOffset = 0;
			} inputs;

			ext::vulkan::enums::PrimitiveTopology::type_t topology = ext::vulkan::enums::PrimitiveTopology::TRIANGLE_LIST;
			ext::vulkan::enums::PolygonMode::type_t fill = ext::vulkan::enums::PolygonMode::FILL;
			ext::vulkan::enums::CullMode::type_t cullMode = ext::vulkan::enums::CullMode::BACK;
			ext::vulkan::enums::Face::type_t frontFace = ext::vulkan::enums::Face::CW;
			float lineWidth = 1.0f;
			bool conservative = false; // a triangle covers every pixel it touches (VK_EXT_conservative_rasterization, where the device has it)

			struct {
				bool test = true;
				bool write = true;
				ext::vulkan::enums::Compare::type_t operation = ext::vulkan::enums::Compare::GREATER_OR_EQUAL;
				float min = 1.0f;
				float max = 0.0f;
				struct {
					bool enable = false;
					float constant = 0;
					float slope = 0;
					float clamp = 0;
				} bias;
			} depth;

		// to-do: port the rest
			struct {
				bool enabled = true;
				bool own = false; // these factors over its render target's attachment's (a sprite that multiplies what is behind)
				VkBlendFactor			srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
				VkBlendFactor			dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				VkBlendOp				colorBlendOp = VK_BLEND_OP_ADD;
				VkBlendFactor			srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
				VkBlendFactor			dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				VkBlendOp				alphaBlendOp = VK_BLEND_OP_ADD;
				VkColorComponentFlags	colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
			} blend;
			
			bool invalidated = false;

			hash_t hash() const;
			bool operator==( const GraphicDescriptor& right ) const { return this->hash() == right.hash(); }
			bool operator!=( const GraphicDescriptor& right ) const { return this->hash() != right.hash(); }
		};
	}
}

namespace std {
	template <>
	struct hash<ext::vulkan::GraphicDescriptor> {
		size_t operator()(const ext::vulkan::GraphicDescriptor& descriptor) const { return descriptor.hash(); }
	};
}
