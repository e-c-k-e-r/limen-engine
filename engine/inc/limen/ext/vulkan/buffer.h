#pragma once

#include <limen/ext/vulkan/vk.h>
#include <limen/utils/memory/vector.h>
#include <utility>

namespace ext {
	namespace vulkan {
		struct Device;

		struct LIMEN_API Buffer {
			ext::vulkan::Device* device = NULL;
			VkBuffer buffer = VK_NULL_HANDLE;
			VkDeviceMemory memory = VK_NULL_HANDLE;
			VkDescriptorBufferInfo descriptor = {
				VK_NULL_HANDLE,
				0,
				0
			};
			VkDeviceSize alignment = 0;
			VkDeviceSize stride = 0;
			void* mapped = nullptr;
			mutable size_t address = {};
			mutable bool written = false; // could technically be deduced with the address being set
			int32_t count = 1;
			bool staged = VK_DEFAULT_STAGE_BUFFERS; // (initialize( device, ... ) sets it too: one created without it is staged all the same)
			bool aliased = false;

			VkBufferUsageFlags usage = 0;
			VkMemoryPropertyFlags memoryProperties = 0;

			VmaAllocation allocation = {};
			VmaAllocationInfo allocationInfo = {};

			void* map( VkDeviceSize size = VK_WHOLE_SIZE, VkDeviceSize offset = 0 ); // NULL for a buffer with no memory
			void unmap();

			void updateDescriptor( VkDeviceSize size = VK_WHOLE_SIZE, VkDeviceSize offset = 0 );
			VkResult allocate( VkBufferCreateInfo ); // what VMA said: not VK_SUCCESS, no buffer (and no allocation)

			uint64_t getAddress() const;
			
			VkDeviceSize getLength() const; // returns the aligned length for the entire buffer
			VkDeviceSize getOffset( size_t = 0 ) const; // returns the offset / stride / length of one object within the buffer

			// what a buffer binding is given while what it names does not exist yet (a scene's arrays before the scene is there): zeros, a uniform's or a storage buffer's
			static Buffer empty;

			~Buffer();
			void initialize( ext::vulkan::Device& device, size_t = {}, bool = VK_DEFAULT_STAGE_BUFFERS );
			void initialize( const void*, VkDeviceSize, VkBufferUsageFlags, VkMemoryPropertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
			bool update( const void*, VkDeviceSize ) const; // returns true if a reallocation occurred (to signal rebuilding command buffers)
			// the buffer holds `length` bytes of which only the given ranges changed, those are what gets copied (packed for a staged buffer)
			bool updateRanges( const void*, VkDeviceSize, const limen::stl::vector<std::pair<size_t, size_t>>& ) const;
			// first `length` bytes copied to `data` once the GPU is done, needs TRANSFER_SRC, waits so not per frame
			bool download( void* data, VkDeviceSize length ) const;
			void destroy(bool = VK_DEFAULT_DEFER_BUFFER_DESTROY);

			void swap( Buffer& );
			Buffer alias() const;
			void aliasBuffer( const Buffer& );
		};
		struct LIMEN_API Buffers {
			size_t requestedAlignment{};
			limen::stl::vector<Buffer> buffers;
			Device* device = NULL;
			bool staged = VK_DEFAULT_STAGE_BUFFERS; // (as initialize sets it: a render mode never calls it)

		//	~Buffers();
			//
			void initialize( Device& device, bool = VK_DEFAULT_STAGE_BUFFERS );
			void destroy( bool = VK_DEFAULT_DEFER_BUFFER_DESTROY );
			//

			size_t initializeBuffer( const void*, VkDeviceSize, VkBufferUsageFlags, VkMemoryPropertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
			bool updateBuffer( const void*, VkDeviceSize, const Buffer& ) const;
			inline bool updateBuffer( const void* data, VkDeviceSize length, size_t index = 0 ) const { return updateBuffer( data, length, buffers.at(index) ); }
		};

		struct AccelerationStructure {
			VkAccelerationStructureKHR handle{VK_NULL_HANDLE};
			size_t deviceAddress{};
			Buffer buffer{};

			size_t instanceID{};
			uint32_t instances = 1;
			bool aliased = false;
		};

		// buffers written whole at once, each as Buffer::update writes one (its copies for the frames in flight, the first time): the staged ones from one
		// staging buffer in one submission, not one each (a frame's particle emitters'); one bigger than it was made is made again, as update does
		struct LIMEN_API BufferWrite { const ext::vulkan::Buffer* buffer = NULL; const void* data = NULL; VkDeviceSize length = 0; };
		void LIMEN_API updateBuffers( const limen::stl::vector<BufferWrite>& writes );
	}
}