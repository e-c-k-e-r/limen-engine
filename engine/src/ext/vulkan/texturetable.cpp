#if LIMEN_USE_VULKAN

#include <limen/ext/vulkan/texturetable.h>
#include <limen/engine/scene/settings.h>
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/texture.h>
#include <limen/engine/ext.h>

#include <algorithm>

namespace {
	// what an entry that is not given a texture holds: the missing one (the checkerboard)
	VkDescriptorImageInfo missing( const ext::vulkan::Texture& texture ) {
		VkDescriptorImageInfo info = {}; info.sampler = texture.sampler.sampler; info.imageView = texture.view; info.imageLayout = texture.layout;
		return info;
	}
	bool same( const VkDescriptorImageInfo& a, const VkDescriptorImageInfo& b ) {
		return a.sampler == b.sampler && a.imageView == b.imageView && a.imageLayout == b.imageLayout;
	}
	uint32_t power( uint32_t n ) { uint32_t p = 1; while ( p < n ) p <<= 1; return p; }
}

ext::vulkan::TextureTable& ext::vulkan::textureTable() {
	static TextureTable table;
	return table;
}

void ext::vulkan::TextureTable::initialize( Device& device ) {
	std::lock_guard<std::mutex> lock( m_mutex );
	if ( layout != VK_NULL_HANDLE ) return;
	m_device = &device;
	m_limit2D = std::max<uint32_t>( 1, limen::scene::settings.max.textures2D );
	m_limitCube = std::max<uint32_t>( 1, limen::scene::settings.max.texturesCube );

	VkDescriptorSetLayoutBinding bindings[2] = {};
	bindings[0].binding = BINDING_CUBEMAPS; bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; bindings[0].descriptorCount = m_limitCube; bindings[0].stageFlags = VK_SHADER_STAGE_ALL;
	bindings[1].binding = BINDING_TEXTURES; bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; bindings[1].descriptorCount = m_limit2D; bindings[1].stageFlags = VK_SHADER_STAGE_ALL;
	// variable count is of the last binding, so 2D images are binding 1
	VkDescriptorBindingFlags flags[2] = {
		VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
		VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT,
	};
	VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags = {};
	bindingFlags.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
	bindingFlags.bindingCount = 2; bindingFlags.pBindingFlags = flags;
	VkDescriptorSetLayoutCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
	info.bindingCount = 2; info.pBindings = bindings; info.pNext = &bindingFlags;
	VK_CHECK_RESULT( vkCreateDescriptorSetLayout( device, &info, nullptr, &layout ) );
	device.descriptorAllocator.reserve( bindings, 2 );
	allocate( std::min<uint32_t>( m_limit2D, 512 ) );
	LIMEN_MSG_DEBUG_IN( Render, "Texture table: {} cube maps, and {} to {} 2D images", m_limitCube, m_count2D, m_limit2D );
}
void ext::vulkan::TextureTable::destroy() {
	std::lock_guard<std::mutex> lock( m_mutex );
	if ( layout != VK_NULL_HANDLE && m_device ) vkDestroyDescriptorSetLayout( *m_device, layout, nullptr );
	layout = VK_NULL_HANDLE; m_set = VK_NULL_HANDLE; m_retired.clear(); m_written2D.clear(); m_writtenCube.clear(); m_count2D = 0; m_device = NULL;
}
void ext::vulkan::TextureTable::allocate( uint32_t count2D ) {
	VkDescriptorSet allocated = VK_NULL_HANDLE;
	LIMEN_ASSERT( m_device->descriptorAllocator.allocate( &allocated, layout, count2D ) );
	if ( m_set != VK_NULL_HANDLE ) m_retired.emplace_back( m_set ); // a frame in flight may be reading it
	m_set = allocated; m_count2D = count2D;
	VkDescriptorImageInfo none = {};
	m_written2D.assign( count2D, none ); m_writtenCube.assign( m_limitCube, none );
}
VkDescriptorSet ext::vulkan::TextureTable::handle() {
	std::lock_guard<std::mutex> lock( m_mutex );
	return m_set;
}
void ext::vulkan::TextureTable::forgetView( VkImageView view ) {
	if ( view == VK_NULL_HANDLE ) return;
	std::lock_guard<std::mutex> lock( m_mutex );
	if ( layout == VK_NULL_HANDLE ) return;
	for ( auto* held : { &m_written2D, &m_writtenCube } ) for ( auto& entry : *held ) if ( entry.imageView == view ) entry = {};
}
void ext::vulkan::TextureTable::forgetSampler( VkSampler sampler ) {
	if ( sampler == VK_NULL_HANDLE ) return;
	std::lock_guard<std::mutex> lock( m_mutex );
	if ( layout == VK_NULL_HANDLE ) return;
	for ( auto* held : { &m_written2D, &m_writtenCube } ) for ( auto& entry : *held ) if ( entry.sampler == sampler ) entry = {};
}
bool ext::vulkan::TextureTable::update( const limen::stl::vector<VkDescriptorImageInfo>& textures2D, const limen::stl::vector<VkDescriptorImageInfo>& cubemaps ) {
	std::lock_guard<std::mutex> lock( m_mutex );
	if ( layout == VK_NULL_HANDLE ) return false;
	uint32_t want = (uint32_t) textures2D.size();
	if ( want > m_limit2D ) {
		if ( !m_told ) { m_told = true; LIMEN_MSG_ERROR( "The scene has {} 2D images and the arrays of the shaders hold {} (engine.scenes.textures.max.2D, which the device caps): the rest draw as the missing texture", want, m_limit2D ); }
		want = m_limit2D;
	}
	bool changed = false;
	if ( want > m_count2D ) {
		allocate( std::min( m_limit2D, std::max<uint32_t>( 256, power( want + want / 4 + 64 ) ) ) );
		changed = true;
	}
	const auto none2D = missing( Texture2D::empty ), noneCube = missing( TextureCube::empty );
	limen::stl::vector<VkWriteDescriptorSet> writes;
	auto runs = [&]( uint32_t binding, limen::stl::vector<VkDescriptorImageInfo>& held, uint32_t length, const limen::stl::vector<VkDescriptorImageInfo>& given, const VkDescriptorImageInfo& none ) {
		uint32_t at = 0;
		while ( at < length ) {
			auto entry = [&]( uint32_t i ) { return i < given.size() ? given[i] : none; };
			if ( same( held[at], entry( at ) ) ) { ++at; continue; }
			uint32_t end = at;
			while ( end < length && !same( held[end], entry( end ) ) ) ++end;
			for ( uint32_t i = at; i < end; ++i ) held[i] = entry( i );
			VkWriteDescriptorSet write = {};
			write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; write.dstSet = m_set; write.dstBinding = binding; write.dstArrayElement = at;
			write.descriptorCount = end - at; write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; write.pImageInfo = &held[at];
			writes.emplace_back( write );
			at = end;
		}
	};
	runs( BINDING_TEXTURES, m_written2D, m_count2D, textures2D, none2D );
	runs( BINDING_CUBEMAPS, m_writtenCube, m_limitCube, cubemaps, noneCube );
	if ( !writes.empty() ) { vkUpdateDescriptorSets( *m_device, (uint32_t) writes.size(), writes.data(), 0, nullptr ); changed = true; }
	return changed;
}

#endif
