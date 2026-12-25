#if LIMEN_USE_VULKAN

#include "graphic_internal.h"

// scene TLAS, created once empty with room for instances so descriptors stay, built by the frame's commands

namespace {
	// what a TLAS of `count` instances is
	VkAccelerationStructureBuildSizesInfoKHR topSizes( ext::vulkan::Device& device, uint32_t count ) {
		VkAccelerationStructureGeometryInstancesDataKHR instancesData{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};

		VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
		geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
		geometry.geometry.instances = instancesData;

		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
		buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
		buildInfo.geometryCount = 1;
		buildInfo.pGeometries = &geometry;
		buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;

		VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
		ext::vulkan::vkGetAccelerationStructureBuildSizesKHR( device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo, &count, &sizes );
		return sizes;
	}
}

void ext::vulkan::Graphic::initializeTopAccelerationStructure( size_t capacity ) {
	auto& device = *this->device;
	capacity = std::max<size_t>( capacity, 64 );
	if ( this->accelerationStructures.tops.empty() ) this->accelerationStructures.tops.resize(1);
	auto& tlas = this->accelerationStructures.tops[0];

	VkPhysicalDeviceAccelerationStructurePropertiesKHR properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
	VkPhysicalDeviceProperties2 deviceProperties2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
	deviceProperties2.pNext = &properties;
	vkGetPhysicalDeviceProperties2( device.physicalDevice, &deviceProperties2 );

	const auto sizes = topSizes( device, uint32_t( capacity ) );

	// retired, not freed: frames in flight read it
	const auto make = [&]( const char* name, size_t size, VkBufferUsageFlags usage, size_t alignment ) -> size_t {
		size = std::max<size_t>( size, 256 );
		size_t index = 0;
		if ( this->metadata.buffers.count( name ) > 0 ) {
			index = this->metadata.buffers[name];
			device.retire( VK_NULL_HANDLE, &this->buffers[index] );
			this->buffers[index].alignment = alignment;
			this->buffers[index].initialize( NULL, size, usage );
		} else {
			this->requestedAlignment = alignment;
			index = this->initializeBuffer( NULL, size, usage );
			this->requestedAlignment = 0;
			this->metadata.buffers[name] = index;
		}
		return index;
	};

	if ( tlas.handle != VK_NULL_HANDLE ) {
		device.retire( tlas.handle );
		tlas.handle = VK_NULL_HANDLE;
	}
	const size_t tlasIndex = make( "tlasBuffer", sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 256 );
	make( "tlasInstance", capacity * sizeof(VkAccelerationStructureInstanceKHR), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, 16 );
	make( "tlasScratch", sizes.buildScratchSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, std::max<size_t>( properties.minAccelerationStructureScratchOffsetAlignment, 256 ) );

	tlas.buffer = this->buffers[tlasIndex].alias();

	VkAccelerationStructureCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
	createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
	createInfo.size = sizes.accelerationStructureSize;
	createInfo.buffer = tlas.buffer.buffer;
	VK_CHECK_RESULT( ext::vulkan::vkCreateAccelerationStructureKHR( device, &createInfo, nullptr, &tlas.handle ) );
	VK_REGISTER_HANDLE( tlas.handle );

	VkAccelerationStructureDeviceAddressInfoKHR addressInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
	addressInfo.accelerationStructure = tlas.handle;
	tlas.deviceAddress = ext::vulkan::vkGetAccelerationStructureDeviceAddressKHR( device, &addressInfo );

	this->accelerationStructures.capacity = capacity;
	this->accelerationStructures.instances = 0;

	// built once empty, so something given before the scene has anything still has a structure
	{
		VkAccelerationStructureGeometryInstancesDataKHR instancesData{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
		instancesData.data.deviceAddress = this->buffers[this->metadata.buffers["tlasInstance"]].getAddress();

		VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
		geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
		geometry.geometry.instances = instancesData;

		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
		buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
		buildInfo.geometryCount = 1;
		buildInfo.pGeometries = &geometry;
		buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
		buildInfo.dstAccelerationStructure = tlas.handle;
		buildInfo.scratchData.deviceAddress = this->buffers[this->metadata.buffers["tlasScratch"]].getAddress();

		VkAccelerationStructureBuildRangeInfoKHR range{ 0, 0, 0, 0 };
		const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;

		auto commandBuffer = device.fetchCommandBuffer( ext::vulkan::QueueEnum::COMPUTE, true );
		device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "buildTLAS[empty]" );
		ext::vulkan::vkCmdBuildAccelerationStructuresKHR( commandBuffer, 1, &buildInfo, &ranges );
		device.flushCommandBuffer( commandBuffer );
	}

	ext::vulkan::getRenderMode( "", true ).rebuild = true;
	limen::renderer::states::rebuild = true;
}

void ext::vulkan::Graphic::updateTopAccelerationStructure( const limen::stl::vector<ext::vulkan::Graphic*>& graphics, const limen::stl::vector<pod::Instance>& instances, const limen::stl::vector<pod::Matrix4f>& modelMatrices, const limen::stl::vector<int32_t>& notOpaque ) {
	if ( this->accelerationStructures.tops.empty() || this->accelerationStructures.tops[0].handle == VK_NULL_HANDLE ) this->initializeTopAccelerationStructure( 16384 );

	limen::stl::vector<VkAccelerationStructureInstanceKHR> instancesVK; instancesVK.reserve( instances.size() );
	for ( auto& graphic : graphics ) {
		if ( graphic->descriptor.aux == 2 ) continue; // (a view model is not in the world rays see)
		for ( auto& blas : graphic->accelerationStructures.bottoms ) {
			if ( blas.handle == VK_NULL_HANDLE ) continue;
			// a mesh in the scene more than once has the instances that follow its first, each a place of the same BLAS
			for ( uint32_t k = 0; k < std::max<uint32_t>( 1u, blas.instances ); ++k ) {
				const size_t instanceID = blas.instanceID + k;
				if ( instanceID >= instances.size() ) break;
				const auto& instance = instances[instanceID];
				if ( instance.objectID >= modelMatrices.size() ) continue;
				// matrices are kept by columns, a row of the transform is a row of the model
				auto mat = limen::matrix::transpose( modelMatrices[instance.objectID] );

				auto& instanceVK = instancesVK.emplace_back();
				limen::stl::memcpy( &instanceVK.transform, &mat, sizeof(instanceVK.transform) );
				instanceVK.instanceCustomIndex 						= instanceID;
				instanceVK.accelerationStructureReference			= blas.deviceAddress;
				instanceVK.flags 									= instance.materialID < notOpaque.size() && notOpaque[instance.materialID] ? VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
				instanceVK.mask 									= 0xFF;
				instanceVK.instanceShaderBindingTableRecordOffset	= 0; // ray queries have no shader binding table
			}
		}
	}

	// more than it has room for: a bigger one, with room to grow
	if ( instancesVK.size() > this->accelerationStructures.capacity ) {
		this->initializeTopAccelerationStructure( std::max<size_t>( instancesVK.size() * 2, this->accelerationStructures.capacity * 2 ) );
	}

	if ( !instancesVK.empty() ) this->buffers[this->metadata.buffers["tlasInstance"]].update( (const void*) instancesVK.data(), instancesVK.size() * sizeof(VkAccelerationStructureInstanceKHR) );

	if ( this->accelerationStructures.instances != instancesVK.size() ) {
		this->accelerationStructures.instances = uint32_t( instancesVK.size() );
		size_t notOpaqueCount = 0; for ( auto& instance : instancesVK ) if ( instance.flags & VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR ) ++notOpaqueCount;
		LIMEN_MSG_DEBUG_IN(Render, "TLAS: {} instances of {} graphics, {} that are not opaque", instancesVK.size(), graphics.size(), notOpaqueCount);
		ext::vulkan::getRenderMode( "", true ).rerecord = true;
	}
}

// refit skinned BLASes in place from the frame's skinned vertices: one barrier, a refit each, one between for shared scratch
void ext::vulkan::Graphic::recordBottomAccelerationStructures( VkCommandBuffer commandBuffer ) const {
	const auto& as = this->accelerationStructures;
	if ( as.refits.empty() || as.refits.size() != as.bottoms.size() ) return;
	if ( this->metadata.buffers.count("blasScratch") == 0 ) return;
	const size_t scratch = this->buffers.at( this->metadata.buffers.at("blasScratch") ).getAddress();

	for ( size_t i = 0; i < as.bottoms.size(); ++i ) {
		if ( as.bottoms[i].handle == VK_NULL_HANDLE ) continue;

		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
		buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
		buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
		buildInfo.geometryCount = 1;
		buildInfo.pGeometries = &as.refits[i].geometry;
		buildInfo.srcAccelerationStructure = as.bottoms[i].handle;
		buildInfo.dstAccelerationStructure = as.bottoms[i].handle;
		buildInfo.scratchData.deviceAddress = scratch;

		const VkAccelerationStructureBuildRangeInfoKHR* range = &as.refits[i].range;
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "refitBLAS" );
		ext::vulkan::vkCmdBuildAccelerationStructuresKHR( commandBuffer, 1, &buildInfo, &range );

		VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0, nullptr );
	}
}

// TLAS of the frame from the instance buffer, with a barrier after it for the shading
void ext::vulkan::Graphic::recordTopAccelerationStructure( VkCommandBuffer commandBuffer ) const {
	const auto& as = this->accelerationStructures;
	if ( as.tops.empty() || as.tops[0].handle == VK_NULL_HANDLE || as.instances == 0 ) return;
	if ( this->metadata.buffers.count("tlasInstance") == 0 || this->metadata.buffers.count("tlasScratch") == 0 ) return;

	{
		VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		barrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0, nullptr );
	}

	VkAccelerationStructureGeometryInstancesDataKHR instancesData{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
	instancesData.data.deviceAddress = this->buffers.at( this->metadata.buffers.at("tlasInstance") ).getAddress();

	VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
	geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
	geometry.geometry.instances = instancesData;

	VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
	buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
	buildInfo.geometryCount = 1;
	buildInfo.pGeometries = &geometry;
	buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
	buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
	buildInfo.dstAccelerationStructure = as.tops[0].handle;
	buildInfo.scratchData.deviceAddress = this->buffers.at( this->metadata.buffers.at("tlasScratch") ).getAddress();

	VkAccelerationStructureBuildRangeInfoKHR range{ as.instances, 0, 0, 0 };
	const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
	device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "buildTLAS" );
	ext::vulkan::vkCmdBuildAccelerationStructuresKHR( commandBuffer, 1, &buildInfo, &ranges );

	VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
	barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
	barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
	vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr );
}

#endif
