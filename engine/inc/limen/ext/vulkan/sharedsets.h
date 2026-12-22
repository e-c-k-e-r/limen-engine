#pragma once

#include <limen/ext/vulkan/texturetable.h>

namespace ext {
	namespace vulkan {
		// a bake's images and the tile it lights (ext::vulkan::bake): its surface pass and its shading declare it
		constexpr uint32_t BAKE_SET = 2;

		// a descriptor set its owner makes and writes, given to every pipeline whose shaders declare its index (its layout, not one built from their
		// bindings) and bound in place of one of the graphic's: the scene's textures (TEXTURE_SET, the texture table), a bake's (BAKE_SET)
		inline bool isSharedSet( uint32_t set ) { return set == TEXTURE_SET || set == BAKE_SET; }
		// its layout (none yet: VK_NULL_HANDLE, and a pipeline created then has one of its own bindings)
		VkDescriptorSetLayout LIMEN_API sharedSetLayout( uint32_t set );
		// the set to bind for a pipeline's layout of one (VK_NULL_HANDLE: the layout is the graphic's own)
		VkDescriptorSet LIMEN_API sharedSetOf( VkDescriptorSetLayout layout );
	}
}
