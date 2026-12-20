#pragma once

#if UF_USE_VULKAN

#include <uf/ext/vulkan/vulkan.h>
#include <uf/utils/memory/vector.h>

#include <mutex>

namespace ext {
	namespace vulkan {
		// scene textures in one descriptor set that every pipeline shares, instead of a copy in each graphic's sets
		constexpr uint32_t TEXTURE_SET = 1;

		struct UF_API TextureTable {
			static constexpr uint32_t BINDING_CUBEMAPS = 0;
			static constexpr uint32_t BINDING_TEXTURES = 1;

			VkDescriptorSetLayout layout = VK_NULL_HANDLE;

			void initialize( Device& device );
			void destroy();
			bool ready() const { return layout != VK_NULL_HANDLE; }
			// what the arrays hold: 2D images then cube maps by slot, true when a descriptor was written
			bool update( const uf::stl::vector<VkDescriptorImageInfo>& textures2D, const uf::stl::vector<VkDescriptorImageInfo>& cubemaps );
			VkDescriptorSet handle();
			// a view or sampler destroyed: what holds it is written again at the next update, even when it is given the same handle (a destroyed handle's value is reused for another)
			void forgetView( VkImageView view );
			void forgetSampler( VkSampler sampler );
			// how long the 2D array is now (what the set was allocated for), and the longest it can be
			uint32_t length2D() const { return m_count2D; }
			uint32_t limit2D() const { return m_limit2D; }
			uint32_t limitCube() const { return m_limitCube; }
		private:
			void allocate( uint32_t count2D );
			Device* m_device = NULL;
			std::mutex m_mutex;
			VkDescriptorSet m_set = VK_NULL_HANDLE;
			uf::stl::vector<VkDescriptorSet> m_retired;
			uint32_t m_count2D = 0, m_limit2D = 0, m_limitCube = 0;
			uf::stl::vector<VkDescriptorImageInfo> m_written2D, m_writtenCube;
			bool m_told = false;
		};

		UF_API TextureTable& textureTable();
	}
}

#endif
