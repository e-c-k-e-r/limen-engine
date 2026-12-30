#if LIMEN_USE_VULKAN

#include "graphic_internal.h"

std::shared_mutex graphicdetail::pipelineMapMutex;
std::shared_mutex graphicdetail::descriptorSetMapMutex;

PFN_vkGetBufferDeviceAddressKHR ext::vulkan::vkGetBufferDeviceAddressKHR = NULL; // = reinterpret_cast<PFN_vkGetBufferDeviceAddressKHR>(vkGetDeviceProcAddr(device, "vkGetBufferDeviceAddressKHR"));
PFN_vkCmdBuildAccelerationStructuresKHR ext::vulkan::vkCmdBuildAccelerationStructuresKHR = NULL; // = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(device, "vkCmdBuildAccelerationStructuresKHR"));
PFN_vkBuildAccelerationStructuresKHR ext::vulkan::vkBuildAccelerationStructuresKHR = NULL; // = reinterpret_cast<PFN_vkBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(device, "vkBuildAccelerationStructuresKHR"));
PFN_vkCreateAccelerationStructureKHR ext::vulkan::vkCreateAccelerationStructureKHR = NULL; // = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkCreateAccelerationStructureKHR"));
PFN_vkDestroyAccelerationStructureKHR ext::vulkan::vkDestroyAccelerationStructureKHR = NULL; // = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkDestroyAccelerationStructureKHR"));
PFN_vkGetAccelerationStructureBuildSizesKHR ext::vulkan::vkGetAccelerationStructureBuildSizesKHR = NULL; // = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(vkGetDeviceProcAddr(device, "vkGetAccelerationStructureBuildSizesKHR"));
PFN_vkGetAccelerationStructureDeviceAddressKHR ext::vulkan::vkGetAccelerationStructureDeviceAddressKHR = NULL; // = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(vkGetDeviceProcAddr(device, "vkGetAccelerationStructureDeviceAddressKHR"));
PFN_vkCmdWriteAccelerationStructuresPropertiesKHR ext::vulkan::vkCmdWriteAccelerationStructuresPropertiesKHR = NULL; // = reinterpret_cast<PFN_vkCreateRayTracingPipelinesKHR>(vkGetDeviceProcAddr(device, "vkCreateRayTracingPipelinesKHR"));
PFN_vkCmdCopyAccelerationStructureKHR ext::vulkan::vkCmdCopyAccelerationStructureKHR = NULL; // = reinterpret_cast<PFN_vkCreateRayTracingPipelinesKHR>(vkGetDeviceProcAddr(device, "vkCreateRayTracingPipelinesKHR"));

ext::vulkan::Graphic::~Graphic() {
	this->destroy();
}
void ext::vulkan::Graphic::initialize( const limen::stl::string& renderModeName ) {
	RenderMode& renderMode = ext::vulkan::getRenderMode(renderModeName, true);
	this->descriptor.renderMode = renderModeName;
	//LIMEN_MSG_DEBUG("RenderMode: {} // {}: {}", renderModeName, renderMode.getName(), renderMode.getType());

	auto* device = renderMode.device;
	if ( !device ) device = &ext::vulkan::device;

	material.initialize( *device );

	ext::vulkan::Buffers::initialize( *device );

	if ( this->accelerationStructures.tops.empty() ) this->accelerationStructures.tops.resize(2);
}
void ext::vulkan::Graphic::initialize( const GraphicDescriptor& descriptor ) {
	update( descriptor );
}
void ext::vulkan::Graphic::update() {
	// update descriptor
	this->descriptor.material = material.metadata.hashes[descriptor.pipeline];
	update( this->descriptor );
}
void ext::vulkan::Graphic::update( const GraphicDescriptor& descriptor ) {
	initializePipeline( descriptor );
	initializeDescriptorSet( descriptor );

	initialized = true;
	material.validate();
}
void ext::vulkan::Graphic::initializePipeline() {
	initializePipeline( this->descriptor );
}
void ext::vulkan::Graphic::initializeMesh( limen::Mesh& mesh, bool buffer ) {
	mesh.updateDescriptor();

	// copy descriptors
	descriptor.inputs.vertex = mesh.vertex;
	descriptor.inputs.index = mesh.index;
	descriptor.inputs.instance = mesh.instance;
	descriptor.inputs.indirect = mesh.indirect;

	// create buffer if not set and requested
	if ( buffer ) {
		// ensures each buffer index reflects nicely
		struct Queue {
			void* data;
			size_t size;
			VkBufferUsageFlags usage;
		};
		limen::stl::vector<Queue> queue;
		descriptor.inputs.bufferOffset = buffers.size(); // buffers.empty() ? 0 : buffers.size() - 1;
		VkBufferUsageFlags baseUsage = ext::vulkan::settings::invariant::deviceAddressing ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR : 0;
	//	VkBufferUsageFlags baseUsage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;

		#define PARSE_INPUT_INITIALIZE(NAME, USAGE){\
			for ( size_t i = 0; i < descriptor.inputs.NAME.attributes.size(); ++i ) {\
				auto& attribute = descriptor.inputs.NAME.attributes[i];\
				if ( attribute.pointer && attribute.length > 0 ) {\
					attribute.buffer = initializeBuffer( (const void*) attribute.pointer, attribute.length, USAGE | baseUsage );\
					this->metadata.buffers[#NAME"["+attribute.descriptor.name+"]"] = attribute.buffer;\
				} else attribute.buffer = -1;\
			}\
		}
		// allocate buffers
		auto previousRequestedAlignment = this->requestedAlignment;
		this->requestedAlignment = 16;
		PARSE_INPUT_INITIALIZE(vertex, ext::vulkan::enums::Buffer::VERTEX | ext::vulkan::enums::Buffer::STORAGE )
		PARSE_INPUT_INITIALIZE(index, ext::vulkan::enums::Buffer::INDEX )
		PARSE_INPUT_INITIALIZE(instance, ext::vulkan::enums::Buffer::VERTEX )
		PARSE_INPUT_INITIALIZE(indirect, ext::vulkan::enums::Buffer::INDIRECT | ext::vulkan::enums::Buffer::STORAGE )
		this->requestedAlignment = previousRequestedAlignment;
	}

	if ( mesh.instance.count == 0 && mesh.instance.attributes.empty() ) {
		descriptor.inputs.instance.count = 1;
	}
}
bool ext::vulkan::Graphic::updateMesh( limen::Mesh& mesh, limen::stl::vector<ext::vulkan::BufferWrite>* writes ) {
	mesh.updateDescriptor();

	descriptor.inputs.vertex = mesh.vertex;
	descriptor.inputs.index = mesh.index;
	descriptor.inputs.instance = mesh.instance;
	descriptor.inputs.indirect = mesh.indirect;

	// create buffer if not set and requested
	// ensures each buffer index reflects nicely
	struct Queue {
		void* data;
		size_t size;
		ext::vulkan::enums::Buffer::type_t usage;
	};
	limen::stl::vector<Queue> queue;

	#define PARSE_INPUT_UPDATE(NAME, USAGE){\
		for ( size_t i = 0; i < descriptor.inputs.NAME.attributes.size(); ++i ) {\
			auto& attribute = descriptor.inputs.NAME.attributes[i];\
			if ( attribute.pointer && attribute.length > 0 ) {\
				const auto& buffer = this->buffers.at( this->metadata.buffers[#NAME"["+attribute.descriptor.name+"]"] );\
				if ( writes && buffer.staged && attribute.length <= buffer.allocationInfo.size ) writes->emplace_back( ext::vulkan::BufferWrite{ &buffer, (const void*) attribute.pointer, attribute.length } );\
				else rebuild = updateBuffer( (const void*) attribute.pointer, attribute.length, buffer ) || rebuild;\
			} else attribute.buffer = -1;\
		}\
	}

	bool rebuild = false;
	auto previousRequestedAlignment = this->requestedAlignment;
	this->requestedAlignment = 16;
	PARSE_INPUT_UPDATE(vertex, ext::vulkan::enums::Buffer::VERTEX)
	PARSE_INPUT_UPDATE(index, ext::vulkan::enums::Buffer::INDEX)
	PARSE_INPUT_UPDATE(instance, ext::vulkan::enums::Buffer::VERTEX)
	PARSE_INPUT_UPDATE(indirect, ext::vulkan::enums::Buffer::INDIRECT)
	this->requestedAlignment = previousRequestedAlignment;

	if ( mesh.instance.count == 0 && mesh.instance.attributes.empty() ) {
		descriptor.inputs.instance.count = 1;
	}
	return rebuild;
}
// BLAS of each draw: static built once and compacted, skinned refit each frame (one for each copy of the skinned vertices: an object's each)
void ext::vulkan::Graphic::generateBottomAccelerationStructures( size_t copies ) {
	auto& device = *this->device;
	const bool skinned = this->metadata.buffers.count("vertexSkinned") > 0;
	copies = skinned ? std::max<size_t>( copies, 1 ) : 1;
	{
		auto& as = this->accelerationStructures;
		for ( auto& blas : as.bottoms ) if ( !blas.aliased ) device.retire( blas.handle );
		as.bottoms.clear();
		as.refits.clear();
	}

	VkPhysicalDeviceAccelerationStructurePropertiesKHR acclerationStructureProperties{};
	VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingPipelineProperties{};
	VkPhysicalDeviceProperties2 deviceProperties2{}; {
		acclerationStructureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;

		rayTracingPipelineProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;
		rayTracingPipelineProperties.pNext = &acclerationStructureProperties;

		deviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		deviceProperties2.pNext = &rayTracingPipelineProperties;

		vkGetPhysicalDeviceProperties2(device.physicalDevice, &deviceProperties2);
	}

	struct BlasData {
		limen::stl::vector<VkAccelerationStructureGeometryKHR> asGeom;
		limen::stl::vector<VkAccelerationStructureBuildRangeInfoKHR> asBuildOffsetInfo;
		VkBuildAccelerationStructureFlagsKHR flags{};

		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
		VkAccelerationStructureBuildSizesInfoKHR sizeInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};

		const VkAccelerationStructureBuildRangeInfoKHR* rangeInfo;
		ext::vulkan::AccelerationStructure as;
		
		ext::vulkan::AccelerationStructure previous;
  	};
  	limen::stl::vector<BlasData> blasDatas;

	// setup BLAS geometry
	{
		auto& mesh = this->descriptor.inputs;

		limen::Mesh::Attribute vertexAttribute;
		size_t vertexBufferAddress{};

		limen::Mesh::Attribute indexAttribute;
		size_t indexBufferAddress{};

		/*if ( mesh.vertex.count )*/{
			for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.descriptor.name == "position" ) vertexAttribute = attribute;
			LIMEN_ASSERT( vertexAttribute.descriptor.name == "position" );

			size_t vertexBufferIndex = (vertexAttribute.buffer) + mesh.bufferOffset;
			if ( this->metadata.buffers.count("vertexSkinned") > 0 ) vertexBufferIndex = this->metadata.buffers["vertexSkinned"];
			vertexBufferAddress = this->buffers[vertexBufferIndex].getAddress();
		}

		if ( mesh.index.count ) {
			indexAttribute = mesh.index.attributes.front();

			size_t indexBufferIndex = (indexAttribute.buffer) + mesh.bufferOffset;
			indexBufferAddress = this->buffers[indexBufferIndex].getAddress();
		}

		if ( mesh.indirect.count ) {
			limen::Mesh::Attribute indirectAttribute = mesh.indirect.attributes.front();
			const pod::DrawCommand* drawCommands = (const pod::DrawCommand*) indirectAttribute.pointer;
			const size_t copyBytes = (size_t) mesh.vertex.count * vertexAttribute.stride; // (a copy of the skinned vertices: the mesh's positions)
			for ( size_t n = 0; n < mesh.indirect.count * copies; ++n ) {
				const size_t i = n / copies, k = n % copies; // (draw-major: a draw's BLAS for each copy in turn)
				const auto& drawCommand = drawCommands[i];

				limen::Mesh::Input vertexInput = mesh.vertex;
				limen::Mesh::Input indexInput = mesh.index;

				vertexInput.first = drawCommand.vertexID;
				vertexInput.count = drawCommand.vertices;

				indexInput.first = drawCommand.indexID;
				indexInput.count = drawCommand.indices;

				auto& blasData = blasDatas.emplace_back();
			//	blasData.as.drawID 					= i;
				blasData.as.instanceID 				= drawCommand.instanceID + k;
				blasData.as.instances 				= skinned ? 1u : std::max<uint32_t>( 1u, std::max( drawCommand.total, drawCommand.instances ) ); // (skinned: a row each)

				VkAccelerationStructureGeometryKHR& asGeom = blasData.asGeom.emplace_back();
				asGeom.sType 						= VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
				asGeom.geometryType					= VK_GEOMETRY_TYPE_TRIANGLES_KHR;
				asGeom.flags						= VK_GEOMETRY_OPAQUE_BIT_KHR | VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;

				VkAccelerationStructureGeometryTrianglesDataKHR& triangles = asGeom.geometry.triangles;
				triangles.sType 					= VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
				triangles.vertexFormat				= (VkFormat) vertexAttribute.descriptor.format;
				triangles.vertexData.deviceAddress	= vertexBufferAddress + k * copyBytes;
				triangles.vertexStride				= vertexAttribute.stride;
				triangles.maxVertex 				= vertexInput.count;

				triangles.indexType					= VK_INDEX_TYPE_NONE_KHR;
				triangles.indexData.deviceAddress	= indexBufferAddress;

				VkAccelerationStructureBuildRangeInfoKHR& offset = blasData.asBuildOffsetInfo.emplace_back();
				offset.firstVertex	 				= vertexInput.first;
				offset.primitiveCount  				= vertexInput.count / 3;
				offset.primitiveOffset 				= indexInput.first * indexInput.size;
				offset.transformOffset 				= 0;

				if ( indexInput.count ) {
					offset.primitiveCount 			= indexInput.count / 3;
					switch ( indexInput.size ) {
						case sizeof( uint8_t): triangles.indexType = VK_INDEX_TYPE_UINT8_EXT; break;
						case sizeof(uint16_t): triangles.indexType = VK_INDEX_TYPE_UINT16; break;
						case sizeof(uint32_t): triangles.indexType = VK_INDEX_TYPE_UINT32; break;
					}
				}
			}
		} else {
			limen::Mesh::Input vertexInput = mesh.vertex;
			limen::Mesh::Input indexInput = mesh.index;

			auto& blasData = blasDatas.emplace_back();
			blasData.as.instanceID 				= 0;

			VkAccelerationStructureGeometryKHR& asGeom = blasData.asGeom.emplace_back();
			asGeom.sType 						= VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
			asGeom.geometryType					= VK_GEOMETRY_TYPE_TRIANGLES_KHR;
			asGeom.flags						= VK_GEOMETRY_OPAQUE_BIT_KHR;

			VkAccelerationStructureGeometryTrianglesDataKHR& triangles = asGeom.geometry.triangles;
			triangles.sType 					= VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
			triangles.vertexFormat				= (VkFormat) vertexAttribute.descriptor.format;
			triangles.vertexData.deviceAddress	= vertexBufferAddress;
			triangles.vertexStride				= vertexAttribute.stride;
			triangles.maxVertex 				= vertexInput.count;

			triangles.indexType					= VK_INDEX_TYPE_NONE_KHR;
			triangles.indexData.deviceAddress	= indexBufferAddress;

			VkAccelerationStructureBuildRangeInfoKHR& offset = blasData.asBuildOffsetInfo.emplace_back();
			offset.firstVertex	 				= vertexInput.first;
			offset.primitiveCount  				= vertexInput.count / 3;
			offset.primitiveOffset 				= indexInput.first * indexInput.size;
			offset.transformOffset 				= 0;

			if ( indexInput.count ) {
				offset.primitiveCount 			= indexInput.count / 3;
				switch ( indexInput.size ) {
					case sizeof( uint8_t): triangles.indexType = VK_INDEX_TYPE_UINT8_EXT; break;
					case sizeof(uint16_t): triangles.indexType = VK_INDEX_TYPE_UINT16; break;
					case sizeof(uint32_t): triangles.indexType = VK_INDEX_TYPE_UINT32; break;
				}
			}
		}
	}

	const bool shouldCompact = !skinned;

	// determine BLAS size and its scratch buffer
	VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
	if ( shouldCompact ) flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
	if ( skinned ) flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
	size_t totalBlasBufferSize{};
	size_t maxScratchBufferSize{};
	for ( auto& blasData : blasDatas ) {
		blasData.buildInfo.type				= VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		blasData.buildInfo.mode				= VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		blasData.buildInfo.flags			= blasData.flags | flags;
		blasData.buildInfo.geometryCount	= static_cast<uint32_t>(blasData.asGeom.size());
		blasData.buildInfo.pGeometries		= blasData.asGeom.data();

		blasData.rangeInfo 					= blasData.asBuildOffsetInfo.data();

		limen::stl::vector<uint32_t> maxPrimCount(blasData.asBuildOffsetInfo.size());
		for(auto _ = 0; _ < blasData.asBuildOffsetInfo.size(); _++) maxPrimCount[_] = blasData.asBuildOffsetInfo[_].primitiveCount;
		
		ext::vulkan::vkGetAccelerationStructureBuildSizesKHR(
			device,
			VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
			&blasData.buildInfo,
			maxPrimCount.data(),
			&blasData.sizeInfo
		);

		blasData.sizeInfo.accelerationStructureSize = ALIGNED_SIZE(blasData.sizeInfo.accelerationStructureSize, 256);
		maxScratchBufferSize = std::max( maxScratchBufferSize, std::max( blasData.sizeInfo.buildScratchSize, blasData.sizeInfo.updateScratchSize ) );
		totalBlasBufferSize += blasData.sizeInfo.accelerationStructureSize;
	}
	if ( blasDatas.empty() ) return;

	// the buffer all of them are in (the one there was is retired)
	size_t blasBufferIndex{};
	if ( this->metadata.buffers.count("blasBuffer") > 0 ) {
		blasBufferIndex = this->metadata.buffers["blasBuffer"];
		device.retire( VK_NULL_HANDLE, &this->buffers.at( blasBufferIndex ) );
		this->buffers.at( blasBufferIndex ).initialize( NULL, totalBlasBufferSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT );
	} else {
		blasBufferIndex = this->initializeBuffer( NULL, totalBlasBufferSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT );
		this->metadata.buffers["blasBuffer"] = blasBufferIndex;
	}
	
	VkQueryPool queryPool{VK_NULL_HANDLE};
	if ( shouldCompact ) {
		VkQueryPoolCreateInfo queryPoolCreateInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
		queryPoolCreateInfo.queryType  = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
		queryPoolCreateInfo.queryCount = blasDatas.size();

		VK_CHECK_RESULT(vkCreateQueryPool(device, &queryPoolCreateInfo, nullptr, &queryPool));
		VK_REGISTER_HANDLE( queryPool );
		vkResetQueryPool(device, queryPool, 0, blasDatas.size());
	}

	uint32_t queryCount{};
	{
		size_t blasBufferOffset = 0;
		scratchBuffer.alignment = acclerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
		scratchBuffer.update( NULL, maxScratchBufferSize );
		
		auto commandBuffer = device.fetchCommandBuffer(ext::vulkan::QueueEnum::COMPUTE, true);
		commandBuffer.afterUploads = true;
		for ( auto i = 0; i < blasDatas.size(); ++i ) {
			auto& blasData = blasDatas[i];

			blasData.as.buffer = this->buffers[blasBufferIndex].alias();
			blasData.as.buffer.descriptor.offset = blasBufferOffset;
			blasBufferOffset += blasData.sizeInfo.accelerationStructureSize;

			VkAccelerationStructureCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
			createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			createInfo.size = blasData.sizeInfo.accelerationStructureSize;
			createInfo.buffer = blasData.as.buffer.buffer;
			createInfo.offset = blasData.as.buffer.descriptor.offset;

			VK_CHECK_RESULT(ext::vulkan::vkCreateAccelerationStructureKHR(device, &createInfo, nullptr, &blasData.as.handle));
			VK_REGISTER_HANDLE( blasData.as.handle );
			
			VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
			accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
			accelerationDeviceAddressInfo.accelerationStructure = blasData.as.handle;

			blasData.as.deviceAddress = ext::vulkan::vkGetAccelerationStructureDeviceAddressKHR(device, &accelerationDeviceAddressInfo);

			// write to BLAS
			blasData.buildInfo.srcAccelerationStructure  = VK_NULL_HANDLE;
			blasData.buildInfo.dstAccelerationStructure  = blasData.as.handle;
			blasData.buildInfo.scratchData.deviceAddress = scratchBuffer.getAddress();

			device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "buildBLAS" );
			ext::vulkan::vkCmdBuildAccelerationStructuresKHR(
				commandBuffer,
				1,
				&blasData.buildInfo,
				&blasData.rangeInfo
			);

			// pipeline barrier here for scratch buffer
			VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
			vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0, nullptr);

			if ( queryPool ) ext::vulkan::vkCmdWriteAccelerationStructuresPropertiesKHR(
				commandBuffer,
				1,
				&blasData.buildInfo.dstAccelerationStructure,
				VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR,
				queryPool,
				queryCount++
			);
		}
		device.flushCommandBuffer(commandBuffer);
	}

	// compact once the build is traced, free the source when the copies are done
	if ( queryPool ) {
		limen::stl::vector<VkDeviceSize> compactSizes(blasDatas.size());
		vkGetQueryPoolResults(device, queryPool, 0, (uint32_t) compactSizes.size(), compactSizes.size() * sizeof(VkDeviceSize), compactSizes.data(), sizeof(VkDeviceSize), VK_QUERY_RESULT_WAIT_BIT);

		size_t queryIndex{};
		size_t totalBlasBufferSize{};
		for ( auto& blasData : blasDatas ) {
			size_t compactedSize = compactSizes[queryIndex++];

			blasData.previous = blasData.as;

			blasData.sizeInfo.accelerationStructureSize = ALIGNED_SIZE(compactedSize, 256);
			totalBlasBufferSize += blasData.sizeInfo.accelerationStructureSize;
		}

		ext::vulkan::Buffer oldBuffer;
		oldBuffer.alignment = acclerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
		oldBuffer.initialize( NULL, totalBlasBufferSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT );
		this->buffers[blasBufferIndex].swap(oldBuffer);
		
		size_t blasBufferOffset{};
		auto commandBuffer = device.fetchCommandBuffer(ext::vulkan::QueueEnum::COMPUTE, true);
		for ( auto& blasData : blasDatas ) {
			blasData.as.buffer = this->buffers[blasBufferIndex].alias();
			blasData.as.buffer.descriptor.offset = blasBufferOffset;
			blasBufferOffset += blasData.sizeInfo.accelerationStructureSize;

			VkAccelerationStructureCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
			createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			createInfo.size = blasData.sizeInfo.accelerationStructureSize;
			createInfo.buffer = blasData.as.buffer.buffer;
			createInfo.offset = blasData.as.buffer.descriptor.offset;

			VK_CHECK_RESULT(ext::vulkan::vkCreateAccelerationStructureKHR(device, &createInfo, nullptr, &blasData.as.handle));
			VK_REGISTER_HANDLE( blasData.as.handle );

			VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
			accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
			accelerationDeviceAddressInfo.accelerationStructure = blasData.as.handle;
			blasData.as.deviceAddress = ext::vulkan::vkGetAccelerationStructureDeviceAddressKHR(device, &accelerationDeviceAddressInfo);

			VkCopyAccelerationStructureInfoKHR copyInfo{VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR};
			copyInfo.src  = blasData.previous.handle;
			copyInfo.dst  = blasData.as.handle;
			copyInfo.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR;
			
			device.LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyBLAS" );
			ext::vulkan::vkCmdCopyAccelerationStructureKHR(commandBuffer, &copyInfo);
		}
		device.flushCommandBuffer(commandBuffer);

		for ( auto& blasData : blasDatas ) device.transient.ass.emplace_back( blasData.previous );
		oldBuffer.destroy(true);
	}

	auto& as = this->accelerationStructures;
	as.bottoms.clear();
	as.refits.clear();
	for ( auto& blasData : blasDatas ) {
		as.bottoms.emplace_back(blasData.as);
		if ( skinned ) {
			auto& refit = as.refits.emplace_back();
			refit.geometry = blasData.asGeom.front();
			refit.range = blasData.asBuildOffsetInfo.front();
		}
	}
	// refit scratch buffer shared by the frame's refits (a barrier between), not the one builds use
	if ( skinned ) {
		if ( this->metadata.buffers.count("blasScratch") > 0 ) {
			auto& scratch = this->buffers.at( this->metadata.buffers["blasScratch"] );
			device.retire( VK_NULL_HANDLE, &scratch );
			scratch.alignment = acclerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
			scratch.initialize( NULL, maxScratchBufferSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT );
		} else {
			this->requestedAlignment = acclerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
			this->metadata.buffers["blasScratch"] = this->initializeBuffer( NULL, maxScratchBufferSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT );
			this->requestedAlignment = 0;
		}
	}

	if ( queryPool ) {
		vkDestroyQueryPool(device, queryPool, nullptr);
		VK_UNREGISTER_HANDLE( queryPool );
	}
}
bool ext::vulkan::Graphic::hasPipeline( const GraphicDescriptor& descriptor ) const {
	std::shared_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
	return pipelines.count( descriptor ) > 0;
}
ext::vulkan::Pipeline& ext::vulkan::Graphic::getPipeline() {
	return getPipeline( descriptor );
}
const ext::vulkan::Pipeline& ext::vulkan::Graphic::getPipeline() const {
	return getPipeline( descriptor );
}
ext::vulkan::Pipeline& ext::vulkan::Graphic::getPipeline( const GraphicDescriptor& descriptor ) {
	{
		std::shared_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
		auto& map = pipelines;
		if ( auto it = map.find( descriptor ); it != map.end() ) return it->second;
	}
	return initializePipeline( descriptor );
}
const ext::vulkan::Pipeline& ext::vulkan::Graphic::getPipeline( const GraphicDescriptor& descriptor ) const {
	if ( !hasPipeline(descriptor) ) LIMEN_EXCEPTION("does not have pipeline");
	std::shared_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
	return pipelines.at(descriptor);
}
bool ext::vulkan::Graphic::hasDescriptorSet( const GraphicDescriptor& descriptor ) const {
	std::shared_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
	return descriptorSets.count( descriptor ) > 0;
}

void ext::vulkan::Graphic::initializeDescriptorSet() {
	initializeDescriptorSet( this->descriptor );
}
ext::vulkan::DescriptorSets& ext::vulkan::Graphic::initializeDescriptorSet( const GraphicDescriptor& descriptor ) {
	auto& pipeline = getPipeline( descriptor );
	DescriptorSets* found; { std::unique_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex ); found = &descriptorSets[descriptor]; }
	auto& descriptorSet = *found;

	// ensure pipeline exists (because we're passing this as const)
	pipeline.initialize(*this, descriptor);

	descriptorSet.initialize(*this, descriptor);
	descriptorSet.update(*this, descriptor);

	return descriptorSet;
}

ext::vulkan::DescriptorSets& ext::vulkan::Graphic::getDescriptorSet() {
	return getDescriptorSet( descriptor );
}
const ext::vulkan::DescriptorSets& ext::vulkan::Graphic::getDescriptorSet() const {
	return getDescriptorSet( descriptor );
}
ext::vulkan::DescriptorSets& ext::vulkan::Graphic::getDescriptorSet( const GraphicDescriptor& descriptor ) {
	if ( !hasDescriptorSet(descriptor) ) return initializeDescriptorSet( descriptor );
	std::shared_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
	return descriptorSets.at(descriptor);
}
const ext::vulkan::DescriptorSets& ext::vulkan::Graphic::getDescriptorSet( const GraphicDescriptor& descriptor ) const {
	if ( !hasDescriptorSet(descriptor) ) LIMEN_EXCEPTION("does not have descriptor set");
	std::shared_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
	return descriptorSets.at(descriptor);
}
size_t ext::vulkan::Graphic::updateDescriptorSets( const limen::stl::string& pipeline, const limen::stl::vector<Shader::Metadata::Definition>& filter ) {
	limen::stl::vector<GraphicDescriptor> keys;
	{
		std::shared_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
		for ( auto& [ key, _ ] : descriptorSets ) if ( key.pipeline == pipeline ) keys.emplace_back( key );
	}
	for ( auto& key : keys ) getDescriptorSet( key ).update( *this, key, filter );
	return keys.size();
}
size_t ext::vulkan::Graphic::updateAllDescriptorSets() {
	if ( !initialized ) return 0;
	limen::stl::vector<GraphicDescriptor> keys;
	{
		std::shared_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
		for ( auto& [ key, _ ] : descriptorSets ) keys.emplace_back( key );
	}
	for ( auto& key : keys ) getDescriptorSet( key ).update( *this, key );
	return keys.size();
}
// the pipelines (shared, aliased) and sets (the pool's) a render mode that is gone drew this with: dropped, and what records them in flight stays valid
size_t ext::vulkan::Graphic::releaseRenderMode( const limen::stl::string& name ) {
	size_t dropped = 0;
	{
		std::unique_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
		for ( auto it = pipelines.begin(); it != pipelines.end(); ) {
			if ( it->first.renderMode != name ) { ++it; continue; }
			it->second.destroy();
			it = pipelines.erase( it );
			++dropped;
		}
	}
	{
		std::unique_lock<std::shared_mutex> lock( graphicdetail::descriptorSetMapMutex );
		for ( auto it = descriptorSets.begin(); it != descriptorSets.end(); ) {
			if ( it->first.renderMode != name ) { ++it; continue; }
			it->second.destroy();
			it = descriptorSets.erase( it );
		}
	}
	return dropped;
}
void ext::vulkan::Graphic::record( VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset ) const {
	return this->record( commandBuffer, descriptor, pass, draw, offset );
}
void ext::vulkan::Graphic::record( VkCommandBuffer commandBuffer, const GraphicDescriptor& descriptor, size_t pass, size_t draw, size_t offset ) const {
	if ( !process ) return;
	if ( !hasPipeline( descriptor ) ) {
	//	LIMEN_MSG_DEBUG("{} has no valid pipeline: renderMode={}, pipeline={}", (void*) this, descriptor.renderMode, descriptor.pipeline);
		return;
	}
	if ( !hasDescriptorSet( descriptor ) ) {
	//	LIMEN_MSG_DEBUG("{} has no valid descriptor set: renderMode={}, pipeline={}", (void*) this, descriptor.renderMode, descriptor.pipeline);
		return;
	}

	auto& pipeline = this->getPipeline( descriptor );
	auto& descriptorSet = this->getDescriptorSet( descriptor );

	if ( !descriptorSet.metadata.process ) return;
	
	pipeline.record( *this, commandBuffer, pass, draw, offset, descriptor.constant );
	descriptorSet.record( *this, descriptor, commandBuffer, pass, draw, offset );

	STATIC_THREAD_LOCAL(limen::stl::vector<const Shader*>, shaders);
	material.getShaders( descriptor.pipeline, shaders );

	uint32_t width = descriptor.bind.width ? descriptor.bind.width : ext::vulkan::settings::width;
	uint32_t height = descriptor.bind.height ? descriptor.bind.height : ext::vulkan::settings::height;
	uint32_t depth = descriptor.bind.depth ? descriptor.bind.depth : 1;

	if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_COMPUTE ) {
		for ( auto* shader : shaders ) {
			if ( shader->descriptor.stage != VK_SHADER_STAGE_COMPUTE_BIT ) continue;
			auto& localSize = shader->metadata.definitions.localSize;
			auto dispatch = pod::Vector3ui{
				std::ceil( (float) width / localSize.x ),
				std::ceil( (float) height / localSize.y ),
				std::ceil( (float) depth / localSize.z ),
			};

			vkCmdDispatch(commandBuffer,
				dispatch.x,
				dispatch.y,
				dispatch.z
			);
		}
		return;
	}
	for ( auto* shader : shaders ) {
		if ( shader->descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) return;
	}

	struct {
		limen::stl::vector<VkBuffer> buffer;
		limen::stl::vector<VkDeviceSize> offset;
	} vertexInstance;

	for ( auto& attribute : descriptor.inputs.vertex.attributes ) {
		vertexInstance.buffer.emplace_back( attribute.buffer < 0 ? VK_NULL_HANDLE : buffers.at(attribute.buffer).buffer );
		vertexInstance.offset.emplace_back( attribute.offset );
	}

	for ( auto& attribute : descriptor.inputs.instance.attributes ) {
		vertexInstance.buffer.emplace_back( attribute.buffer < 0 ? VK_NULL_HANDLE : buffers.at(attribute.buffer).buffer );
		vertexInstance.offset.emplace_back( attribute.offset );
	}

	struct {
		VkBuffer buffer = NULL;
		VkDeviceSize offset = 0;
		size_t binding = 0;
		size_t index = 0;
	} index, indirect;

	for ( auto& buffer : buffers ) {
		if ( !index.buffer && buffer.usage & ext::vulkan::enums::Buffer::INDEX ) index.buffer = buffer.buffer;
		if ( !indirect.buffer && buffer.usage & ext::vulkan::enums::Buffer::INDIRECT ) indirect.buffer = buffer.buffer;
	}

	if ( !vertexInstance.buffer.empty() ) {
		vkCmdBindVertexBuffers( commandBuffer, 0, vertexInstance.buffer.size(), vertexInstance.buffer.data(), vertexInstance.offset.data() );
	}

	if ( index.buffer ) {
		VkIndexType indicesType = VK_INDEX_TYPE_UINT32;
		switch ( descriptor.inputs.index.size ) {
			case 1: indicesType = VK_INDEX_TYPE_UINT8_EXT; break;
			case 2: indicesType = VK_INDEX_TYPE_UINT16; break;
			case 4: indicesType = VK_INDEX_TYPE_UINT32; break;
			default:
				LIMEN_EXCEPTION("invalid indices size of {}", (int) descriptor.inputs.index.size);
			break;
		}
		vkCmdBindIndexBuffer(commandBuffer, index.buffer, index.offset, indicesType);
	}
	const bool cpuSideIndirection = false;
	if ( index.buffer && indirect.buffer && cpuSideIndirection ) {
		auto& indirectAttribute = descriptor.inputs.indirect.attributes.front();
		const pod::DrawCommand* drawCommands = (const pod::DrawCommand*) indirectAttribute.pointer;
		for ( auto i = 0; i < descriptor.inputs.indirect.count; ++i ) {
			auto& drawCommand = drawCommands[i];
			vkCmdDrawIndexed(commandBuffer,
				drawCommand.indices, // indexCount
				drawCommand.instances, // instanceCount
				drawCommand.indexID, // firstIndex
				drawCommand.vertexID, // vertexOffset
				drawCommand.instanceID // firstInstance
			);
		}
	} else if ( index.buffer && indirect.buffer ) {
		if ( device->enabledFeatures.multiDrawIndirect || descriptor.inputs.indirect.count <= 1 ) {
			vkCmdDrawIndexedIndirect(commandBuffer, indirect.buffer,
				descriptor.inputs.indirect.offset, // offset
				descriptor.inputs.indirect.count, // drawCount
				descriptor.inputs.indirect.size // stride
			);
		} else {
			for ( auto i = 0; i < descriptor.inputs.indirect.count; ++i ) {
				vkCmdDrawIndexedIndirect(commandBuffer, indirect.buffer,
					descriptor.inputs.indirect.offset + i * descriptor.inputs.indirect.size, // offset
					1, // drawCount
					descriptor.inputs.indirect.size // stride
				);
			}
		}
	} else if ( index.buffer && !indirect.buffer ) {
		vkCmdDrawIndexed(commandBuffer,
			descriptor.inputs.index.count, // indexCount
			descriptor.inputs.instance.count, // instanceCount
			descriptor.inputs.index.first, // firstIndex
			descriptor.inputs.vertex.first, // vertexOffset
			descriptor.inputs.instance.first // firstInstance
		);
	} else if ( !vertexInstance.buffer.empty() && indirect.buffer ) {
		vkCmdDrawIndexedIndirect(commandBuffer, indirect.buffer,
			descriptor.inputs.indirect.offset, // offset
			descriptor.inputs.indirect.count, // drawCount
			descriptor.inputs.indirect.size // stride
		);
	} else/* if ( !vertexInstance.buffer.empty() && !indirect.buffer ) */{
		vkCmdDraw(commandBuffer,
			descriptor.inputs.vertex.count, // vertexCount
			descriptor.inputs.instance.count, // instanceCount
			descriptor.inputs.vertex.first, // firstVertex
			descriptor.inputs.instance.first // firstInstance
		);
	}
}
void ext::vulkan::Graphic::destroy() {
	if ( device ) {
		for ( auto& as : accelerationStructures.bottoms ) {
			if ( as.aliased ) continue;
			ext::vulkan::vkDestroyAccelerationStructureKHR(*device, as.handle, nullptr);
			VK_UNREGISTER_HANDLE( as.handle );
		}
		accelerationStructures.bottoms.clear();
		
		for ( auto& as : accelerationStructures.tops ) {
			if ( as.aliased ) continue;
			ext::vulkan::vkDestroyAccelerationStructureKHR(*device, as.handle, nullptr);
			VK_UNREGISTER_HANDLE( as.handle );
		}
		accelerationStructures.tops.clear();
	}
	{
		std::unique_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
		for ( auto& pair : pipelines ) pair.second.destroy();
		pipelines.clear();
	}
	
	for ( auto& pair : descriptorSets ) pair.second.destroy();
	descriptorSets.clear();

	material.destroy();
	ext::vulkan::Buffers::destroy();
//	ext::vulkan::states::rebuild = true;
}

#include <limen/utils/string/hash.h>
ext::vulkan::GraphicDescriptor::hash_t ext::vulkan::GraphicDescriptor::hash() const {
	size_t seed{};
	limen::hash( seed, aux, subpass, renderMode, renderTarget, material, pipeline, topology, cullMode, fill, lineWidth, conservative, frontFace, depth.test, depth.write, depth.operation, depth.bias.enable, depth.bias.constant, depth.bias.slope, depth.bias.clamp );
	return seed;
}

#endif
