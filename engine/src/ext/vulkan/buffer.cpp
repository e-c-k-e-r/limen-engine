#if LIMEN_USE_VULKAN

#define VMA_VULKAN_VERSION 1002000
#define VMA_DEFAULT_LARGE_HEAP_BLOCK_SIZE (200ull * 1024 * 1024)
#define VMA_IMPLEMENTATION

#include <limen/ext/vulkan/buffer.h>
#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/vulkan/device.h>
#include <limen/utils/memory/memcpy.h>

namespace {
	// an overwrite: the copies submitted to the queue before it finish first (two in one frame to one place: the later lands last)
	void afterCopies( VkCommandBuffer commandBuffer ) {
		VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr );
	}
}

void ext::vulkan::Buffer::swap( ext::vulkan::Buffer& buffer ) {
	std::swap(this->aliased, buffer.aliased);
	std::swap(this->device, buffer.device);
	std::swap(this->buffer, buffer.buffer);
	std::swap(this->memory, buffer.memory);
	std::swap(this->descriptor, buffer.descriptor);
	std::swap(this->alignment, buffer.alignment);
	std::swap(this->stride, buffer.stride);
	std::swap(this->address, buffer.address);
	std::swap(this->mapped, buffer.mapped);
	std::swap(this->usage, buffer.usage);
	std::swap(this->memoryProperties, buffer.memoryProperties);
	std::swap(this->allocation, buffer.allocation);
	std::swap(this->allocationInfo, buffer.allocationInfo);
	std::swap(this->count, buffer.count);
	std::swap(this->written, buffer.written);
	std::swap(this->staged, buffer.staged);
}
ext::vulkan::Buffer ext::vulkan::Buffer::empty;

ext::vulkan::Buffer ext::vulkan::Buffer::alias() const {
	ext::vulkan::Buffer buffer;
	buffer.aliasBuffer(*this);
	return buffer;
}
void ext::vulkan::Buffer::aliasBuffer( const ext::vulkan::Buffer& buffer ) {
	this->aliased = true;
	this->device = buffer.device;
	this->buffer = buffer.buffer;
	this->memory = buffer.memory;
	this->descriptor = buffer.descriptor;
	this->alignment = buffer.alignment;
	this->stride = buffer.stride;
	this->address = buffer.address;
	this->mapped = buffer.mapped;
	this->usage = buffer.usage;
	this->memoryProperties = buffer.memoryProperties;
	this->allocation = buffer.allocation;
	this->allocationInfo = buffer.allocationInfo;
	this->count = buffer.count;
	this->written = buffer.written;
	this->staged = buffer.staged;
}

void* ext::vulkan::Buffer::map( VkDeviceSize size, VkDeviceSize offset ) {
	if ( !allocation ) return nullptr;
	if ( !mapped && vmaMapMemory( allocator, allocation, &mapped ) != VK_SUCCESS ) { mapped = nullptr; return nullptr; }
	return static_cast<char*>(mapped) + offset;
}
void ext::vulkan::Buffer::unmap() {
	if ( !mapped ) return;
	vmaUnmapMemory( allocator, allocation );
	mapped = nullptr;
}

void ext::vulkan::Buffer::updateDescriptor( VkDeviceSize size, VkDeviceSize offset ) {
	descriptor.offset = offset;
	descriptor.buffer = buffer;
	descriptor.range = size;
}

VkResult ext::vulkan::Buffer::allocate( VkBufferCreateInfo bufferCreateInfo ) {
	VmaAllocationCreateInfo allocCreateInfo = {};
	
	allocCreateInfo.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
	allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
	if ( bufferCreateInfo.usage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT) ) {
		allocCreateInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	}

	// (none of 0 bytes: VMA refuses it)
	const VkResult result = bufferCreateInfo.size ? vmaCreateBufferWithAlignment( allocator, &bufferCreateInfo, &allocCreateInfo, alignment, &buffer, &allocation, &allocationInfo ) : VK_ERROR_INITIALIZATION_FAILED;
	if ( result != VK_SUCCESS ) {
		LIMEN_MSG_ERROR( "Vulkan: a buffer of {} bytes (usage {:#x}) was not made: {}", (size_t) bufferCreateInfo.size, (uint32_t) bufferCreateInfo.usage, ext::vulkan::errorString( result ) );
		buffer = VK_NULL_HANDLE; allocation = {}; allocationInfo = {};
		return result;
	}
	// size is the buffer's, as OpenGL has it, not the allocation's which is larger when aligned
	// an update that fits the allocation but not the buffer would copy past its end and not grow it, which lets the descriptor cover it
	allocationInfo.size = bufferCreateInfo.size;
	VK_REGISTER_HANDLE( buffer );
	return VK_SUCCESS;
}

size_t ext::vulkan::Buffer::getAddress() const {
//	if ( !(usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ) LIMEN_MSG_DEBUG("CALLING GETADDRESS ON BUFFER WITHOUT ADDRESS BIT: {}", fmt::ptr(this->buffer));
	if ( this->address ) return this->address;

	VkBufferDeviceAddressInfoKHR info{};
	info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	info.buffer = buffer;
	return (this->address = vkGetBufferDeviceAddressKHR(this->device ? *this->device : ext::vulkan::device, &info));
}

size_t ext::vulkan::Buffer::getLength( ) const {
	return allocationInfo.size;
}
size_t ext::vulkan::Buffer::getOffset( size_t i ) const {
	return this->stride * i;
}

ext::vulkan::Buffer::~Buffer() {
//	this->destroy(); // bad, will get called every time a vector gets resized, buffer owners will clean it up in their own destructors
}
void ext::vulkan::Buffer::initialize( ext::vulkan::Device& device, size_t alignment, bool staged ) {
	this->device = &device;
	this->alignment = alignment;
	this->staged = staged;
}
void ext::vulkan::Buffer::destroy(bool defer) {
	if ( !device || aliased ) return;
	if ( defer ) {
		ext::vulkan::mutex.lock();
		device->transient.buffers.emplace_back(*this);
		ext::vulkan::mutex.unlock();
	} else if ( buffer ) {
		vmaDestroyBuffer( allocator, buffer, allocation );
		VK_UNREGISTER_HANDLE( buffer );
	}

	this->buffer = {};
	this->memory = {};
	this->descriptor = {};
//	this->alignment = {};
	this->stride = {};
	this->address = {};
	this->mapped = {};
//	this->usage = {};
//	this->memoryProperties = {};
	this->allocation = {};
	this->allocationInfo = {};
	this->count = 1;
	this->written = false;
	this->staged = VK_DEFAULT_STAGE_BUFFERS;
}
void ext::vulkan::Buffer::initialize( const void* data, VkDeviceSize length, VkBufferUsageFlags usage, VkMemoryPropertyFlags memoryProperties ) {
	if ( !device ) device = &ext::vulkan::device;
	if ( this->staged ) usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT; // implicitly set properties

	// assume all UBOs are dynamic
	auto totalLength = (this->stride = length);
	if ( VK_UBO_USE_N_BUFFERS && usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT ) {
		this->count = ext::vulkan::swapchain.buffers;
		this->alignment = device->properties.limits.minUniformBufferOffsetAlignment;
		this->stride = ALIGNED_SIZE( length, this->alignment );
		totalLength = this->stride * this->count;
	}
	if ( device->createBuffer( nullptr, totalLength, usage, memoryProperties, *this ) != VK_SUCCESS ) return; // (none: an update does nothing)

	if ( length != totalLength ) this->updateDescriptor( length, 0 );
	if ( data && length ) update( data, length );
}
bool ext::vulkan::Buffer::update( const void* data, VkDeviceSize length ) const {
//	if ( !data || !length ) return false;
	if ( !length ) return false;
	if ( !buffer ) return false;

	// to-do: fix this because it's a thorn in my side when a mesh needs to update
	if ( length > allocationInfo.size ) {
		//LIMEN_MSG_WARNING("Buffer update of {} exceeds buffer size of {}", length, allocationInfo.size);

		auto savedUsage = usage;
		auto savedMemProps = memoryProperties;
		auto savedAlignment = alignment;

		Buffer& self = const_cast<Buffer&>(*this);

		self.destroy(true);
		self.initialize(*device, savedAlignment);
		self.initialize(data, length, savedUsage, savedMemProps);

		return true;
	}
	if ( !data ) return false;

	// a copy for each frame in flight: what is written fits in one, else it spills into the next
	if ( this->count > 1 && this->stride && length > this->stride ) {
		LIMEN_MSG_ERROR( "Vulkan: {} bytes written into a buffer's copies of {} bytes each: cut to that", length, this->stride );
		length = this->stride;
	}

	bool broadcast = !this->written;
	this->written = true;

	STATIC_THREAD_LOCAL(limen::stl::vector<VkBufferCopy>, regions);

	if ( broadcast && this->count > 1 ) {
		for ( size_t i = 0; i < this->count; i++ ) {
			auto& region = regions.emplace_back();
			region.size = length;
			region.srcOffset = 0;
			region.dstOffset = this->getOffset( i );
		}
	} else {
		auto& region = regions.emplace_back();
		region.size = length;
		region.srcOffset = 0;
		region.dstOffset = 0;
		if ( VK_UBO_USE_N_BUFFERS && this->count == ext::vulkan::swapchain.buffers ) {
			region.dstOffset = this->getOffset( states::currentBuffer );
		}
	}

	if ( !this->staged ) {
		auto* self = const_cast<ext::vulkan::Buffer*>(this);
		void* map = self->map(length);
		if ( !map ) return false;
		for ( const auto& region : regions ) limen::stl::memcpy(static_cast<char*>(map) + region.dstOffset, data, length);
		self->unmap();
		return false;
	}

	ext::vulkan::Device* device = this->device ? this->device : &ext::vulkan::device;
	
	Buffer staging = device->fetchTransientBuffer(
		data, length,
		VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
	);
	if ( !staging.buffer ) return false;
	auto commandBuffer = device->fetchCommandBuffer( QueueEnum::TRANSFER ); // waits on finish
	commandBuffer.afterFrames = !broadcast; // (over what a frame may be reading: the frames submitted before it finish first)
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyBuffer" );
		if ( !broadcast ) ::afterCopies( commandBuffer );
		vkCmdCopyBuffer(commandBuffer, staging.buffer, buffer, regions.size(), regions.data());
	device->flushCommandBuffer(commandBuffer);
	return false;
}
void ext::vulkan::updateBuffers( const limen::stl::vector<BufferWrite>& writes ) {
	struct Copy { VkBuffer to; size_t first, count; };
	STATIC_THREAD_LOCAL(limen::stl::vector<uint8_t>, blob);
	STATIC_THREAD_LOCAL(limen::stl::vector<VkBufferCopy>, regions);
	STATIC_THREAD_LOCAL(limen::stl::vector<Copy>, copies);
	bool afterFrames = false;
	ext::vulkan::Device* device = NULL;
	for ( const auto& w : writes ) {
		const auto* b = w.buffer;
		if ( !b || !b->buffer || !w.length || !w.data ) continue;
		// (what Buffer::update does alone: made again bigger, or written where it is mapped)
		if ( w.length > b->allocationInfo.size || !b->staged ) { b->update( w.data, w.length ); continue; }
		VkDeviceSize length = w.length;
		if ( b->count > 1 && b->stride && length > b->stride ) length = b->stride;
		const bool broadcast = !b->written;
		b->written = true;
		afterFrames = afterFrames || !broadcast;
		if ( !device ) device = b->device ? b->device : &ext::vulkan::device;
		const VkDeviceSize at = blob.size();
		blob.insert( blob.end(), (const uint8_t*) w.data, (const uint8_t*) w.data + length );
		Copy copy{ b->buffer, regions.size(), 0 };
		if ( broadcast && b->count > 1 ) {
			for ( size_t i = 0; i < b->count; ++i ) regions.emplace_back( VkBufferCopy{ at, b->getOffset( i ), length } );
		} else {
			const VkDeviceSize offset = VK_UBO_USE_N_BUFFERS && b->count == ext::vulkan::swapchain.buffers ? b->getOffset( states::currentBuffer ) : 0;
			regions.emplace_back( VkBufferCopy{ at, offset, length } );
		}
		copy.count = regions.size() - copy.first;
		copies.emplace_back( copy );
	}
	if ( copies.empty() ) return;
	Buffer staging = device->fetchTransientBuffer( blob.data(), blob.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
	if ( !staging.buffer ) return;
	auto commandBuffer = device->fetchCommandBuffer( QueueEnum::TRANSFER );
	commandBuffer.afterFrames = afterFrames; // (over what a frame may be reading: the frames submitted before it finish first)
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyBuffers" );
		if ( afterFrames ) ::afterCopies( commandBuffer );
		for ( const auto& copy : copies ) vkCmdCopyBuffer( commandBuffer, staging.buffer, copy.to, (uint32_t) copy.count, regions.data() + copy.first );
	device->flushCommandBuffer( commandBuffer );
}
bool ext::vulkan::Buffer::download( void* data, VkDeviceSize length ) const {
	if ( !buffer || !data || !length || length > allocationInfo.size ) return false;
	ext::vulkan::Device* device = this->device ? this->device : &ext::vulkan::device;
	ext::vulkan::synchronize();
	if ( !this->staged && this->memoryProperties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ) {
		auto* self = const_cast<ext::vulkan::Buffer*>(this);
		const void* mapped = self->map( length );
		if ( mapped ) limen::stl::memcpy( data, mapped, length );
		self->unmap();
		return mapped != nullptr;
	}
	if ( !( usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT ) ) return false;

	VkBufferCreateInfo info = ext::vulkan::initializers::bufferCreateInfo( VK_BUFFER_USAGE_TRANSFER_DST_BIT, length );
	VmaAllocationCreateInfo allocationCreateInfo = {};
	allocationCreateInfo.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
	VkBuffer staging = VK_NULL_HANDLE; VmaAllocation allocation = {}; VmaAllocationInfo allocationInfo = {};
	if ( vmaCreateBuffer( allocator, &info, &allocationCreateInfo, &staging, &allocation, &allocationInfo ) != VK_SUCCESS ) return false;
	{
		auto commandBuffer = device->fetchCommandBuffer( QueueEnum::TRANSFER, true );
		VkBufferCopy region = { 0, 0, length };
		vkCmdCopyBuffer( commandBuffer, buffer, staging, 1, &region );
		device->flushCommandBuffer( commandBuffer );
	}
	void* mapped = NULL;
	const bool ok = vmaMapMemory( allocator, allocation, &mapped ) == VK_SUCCESS;
	if ( ok ) {
		vmaInvalidateAllocation( allocator, allocation, 0, length );
		limen::stl::memcpy( data, mapped, length );
		vmaUnmapMemory( allocator, allocation );
	}
	vmaDestroyBuffer( allocator, staging, allocation );
	return ok;
}
bool ext::vulkan::Buffer::updateRanges( const void* data, VkDeviceSize length, const limen::stl::vector<std::pair<size_t, size_t>>& spans ) const {
	if ( !length || !buffer ) return false;
	if ( length > allocationInfo.size || !this->written || this->count != 1 ) return update( data, length );
	if ( !data || spans.empty() ) return false;

	limen::stl::vector<VkBufferCopy> regions;
	regions.reserve( spans.size() );
	size_t packed = 0;
	for ( const auto& [ offset, size ] : spans ) {
		if ( offset >= length ) continue;
		const size_t clamped = std::min<size_t>( size, length - offset );
		if ( !clamped ) continue;
		auto& region = regions.emplace_back();
		region.srcOffset = packed;
		region.dstOffset = offset;
		region.size = clamped;
		packed += clamped;
	}
	if ( regions.empty() ) return false;

	if ( !this->staged ) {
		auto* self = const_cast<ext::vulkan::Buffer*>(this);
		char* map = static_cast<char*>( self->map( length ) );
		if ( !map ) return false;
		for ( const auto& region : regions ) limen::stl::memcpy( map + region.dstOffset, static_cast<const char*>( data ) + region.dstOffset, region.size );
		self->unmap();
		return false;
	}

	limen::stl::vector<uint8_t> blob( packed );
	for ( const auto& region : regions ) limen::stl::memcpy( blob.data() + region.srcOffset, static_cast<const char*>( data ) + region.dstOffset, region.size );

	ext::vulkan::Device* device = this->device ? this->device : &ext::vulkan::device;
	Buffer staging = device->fetchTransientBuffer(
		blob.data(), packed,
		VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
	);
	if ( !staging.buffer ) return false;
	auto commandBuffer = device->fetchCommandBuffer( QueueEnum::TRANSFER ); // waits on finish
	commandBuffer.afterFrames = true; // (as update's)
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyBufferRanges" );
		::afterCopies( commandBuffer );
		vkCmdCopyBuffer(commandBuffer, staging.buffer, buffer, regions.size(), regions.data());
	device->flushCommandBuffer(commandBuffer);
	return false;
}

//
// Buffers
void ext::vulkan::Buffers::initialize( Device& device, bool staged ) {
	this->device = &device;
	this->staged = staged;
}
/*
ext::vulkan::Buffers::~Buffers() {
	for ( auto& buffer : buffers ) buffer.destroy();
	buffers.clear();
}
*/
void ext::vulkan::Buffers::destroy(bool defer) {
	for ( auto& buffer : buffers ) if ( buffer.device ) buffer.destroy(defer);
	buffers.clear();
}

size_t ext::vulkan::Buffers::initializeBuffer( const void* data, VkDeviceSize length, VkBufferUsageFlags usage, VkMemoryPropertyFlags memoryProperties ) {
	size_t index = buffers.size();
	auto& buffer = buffers.emplace_back();
	buffer.initialize( *device, requestedAlignment, this->staged );
	buffer.initialize( data, length, usage, memoryProperties );
	return index;
}
bool ext::vulkan::Buffers::updateBuffer( const void* data, VkDeviceSize length, const Buffer& buffer ) const {
	return buffer.update( data, length );
}
#endif