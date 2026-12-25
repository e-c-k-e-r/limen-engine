#if LIMEN_USE_VULKAN

#include "graphic_internal.h"
#include <limen/ext/vulkan/sharedsets.h>

#define USE_SHARED_PIPELINES 1

limen::stl::unordered_map<size_t, ext::vulkan::Pipeline> ext::vulkan::Pipeline::pipelines;

namespace {
	// guards Pipeline::pipelines, held across vkCreate*Pipelines, rare
	std::mutex sharedPipelineMutex;
	// a lock per shared pipeline, created on demand: the compile takes seconds so only same-pipeline waiters block
	limen::stl::unordered_map<size_t, std::mutex> sharedPipelineEntryMutexes;

	size_t sharedPipelineKey( const ext::vulkan::Graphic& graphic, const ext::vulkan::GraphicDescriptor& d ) {
		auto mix = []( size_t& seed, const void* data, size_t size ) {
			for ( size_t i = 0; i < size; ++i ) seed = ( seed ^ ((const uint8_t*) data)[i] ) * 1099511628211ull;
		};
		size_t seed = d.hash();
		limen::hash( seed, d.depth.min, d.depth.max, d.bind.point, d.blend.enabled, d.blend.own, (int) d.blend.srcColorBlendFactor, (int) d.blend.dstColorBlendFactor, (int) d.blend.colorBlendOp,
			(int) d.blend.srcAlphaBlendFactor, (int) d.blend.dstAlphaBlendFactor, (int) d.blend.alphaBlendOp, (uint32_t) d.blend.colorWriteMask );
		for ( auto& attribute : d.inputs.vertex.attributes ) limen::hash( seed, (size_t) attribute.descriptor.size, (int) attribute.descriptor.format );
		for ( auto* shader : graphic.material.getShaders( d.pipeline ) ) {
			limen::hash( seed, shader->filename, (uint32_t) shader->descriptor.stage );
			if ( size_t size = shader->specializationConstants.size() ) mix( seed, (const void*) shader->specializationConstants, size );
		}
		return seed;
	}
}
void ext::vulkan::Pipeline::destroyShared() {
	std::lock_guard<std::mutex> lock( ::sharedPipelineMutex );
	for ( auto& pair : pipelines ) pair.second.destroy();
	pipelines.clear();
}

void ext::vulkan::Pipeline::initialize( const Graphic& graphic ) {
	return this->initialize( graphic, graphic.descriptor );
}
void ext::vulkan::Pipeline::initialize( const Graphic& graphic, const GraphicDescriptor& descriptor ) {
	if ( pipeline != VK_NULL_HANDLE ) return;

	this->device = graphic.device;
	this->descriptor = descriptor;
	Device& device = *graphic.device;

	auto shaders = graphic.material.getShaders( descriptor.pipeline );
	assert( shaders.size() > 0 );
	
	limen::stl::vector<VkDescriptorSetLayoutBinding> descriptorSetLayoutBindings;
	limen::stl::vector<VkPushConstantRange> pushConstantRanges;
	limen::stl::vector<VkDescriptorPoolSize> poolSizes;
	limen::stl::unordered_map<VkDescriptorType, uint32_t> descriptorTypes;

	limen::stl::vector<VkPipelineColorBlendAttachmentState> blendAttachmentStates;
	limen::stl::vector<VkPipelineShaderStageCreateInfo> shaderDescriptors;
	limen::stl::vector<VkSpecializationInfo> shaderSpecializationInfos;
	limen::stl::vector<VkVertexInputBindingDescription> inputBindingDescriptions;
	limen::stl::vector<VkVertexInputAttributeDescription> attributeDescriptions;

	limen::stl::map<uint32_t, limen::stl::vector<VkDescriptorSetLayoutBinding>> pipelineBindingsBySet;
	limen::stl::map<uint32_t, limen::stl::vector<VkDescriptorBindingFlags>> pipelineBindingFlagsBySet;
	
	{
		uint32_t maxSetIndex = 0;
		bool hasDynamicBuffer = false;

		for ( auto* shader : shaders ) {
			for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) {
				for ( auto& binding : bindings ) {
					switch ( binding.descriptorType ) {
						case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
						case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
							hasDynamicBuffer = true;
						break;
					}
				}
			}
		}

		for ( auto* shader : shaders ) {
			for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) {
				maxSetIndex = MAX(maxSetIndex, setIndex);

				auto& pipelineBindings = pipelineBindingsBySet[setIndex];
				auto& pipelineFlags = pipelineBindingFlagsBySet[setIndex];

				for ( auto& binding : bindings ) {
					// Check if we already added this binding (e.g. Vertex and Fragment both use Set 0 Binding 0)
					auto it = std::find_if(pipelineBindings.begin(), pipelineBindings.end(),
						[&](const VkDescriptorSetLayoutBinding& b) { return b.binding == binding.binding; });

					if ( it != pipelineBindings.end() ) {
						// Merge stage flags so the single layout knows it's used in both stages
						it->stageFlags |= binding.stageFlags;
					} else {
						// New binding
						pipelineBindings.emplace_back( binding );
						auto& flags = pipelineFlags.emplace_back();

						flags |= VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
						if ( !hasDynamicBuffer ) flags |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
					}
				}
			}

			size_t offset = 0;
			for ( auto& pushConstant : shader->pushConstants ) {
				size_t len = pushConstant.data().len;
				if ( len <= 0 || len > device.properties.limits.maxPushConstantsSize ) {
					VK_DEBUG_VALIDATION_MESSAGE("Invalid push constant length of {} for shader {}", len, shader->filename);
				//	goto PIPELINE_INITIALIZATION_INVALID;
					len = device.properties.limits.maxPushConstantsSize;
				}
				pushConstantRanges.emplace_back(ext::vulkan::initializers::pushConstantRange(
					shader->descriptor.stage,
					len,
					offset
				));
				offset += len;
			}
		}

		descriptorSetLayouts.clear();
		descriptorSetLayouts.resize(maxSetIndex + 1, VK_NULL_HANDLE);

		for ( uint32_t set = 0; set <= maxSetIndex; ++set ) {
			auto& bindings = pipelineBindingsBySet[set];
			auto& bindingFlags = pipelineBindingFlagsBySet[set];

			// a shared set's layout, not one built from its shaders: the scene's texture table (cube maps at 0, 2D images at 1), a bake's
			if ( !bindings.empty() ) if ( VkDescriptorSetLayout shared = ext::vulkan::sharedSetLayout( set ) ) {
				if ( set == ext::vulkan::TEXTURE_SET ) for ( auto& binding : bindings ) LIMEN_ASSERT_MSG( binding.binding == ext::vulkan::TextureTable::BINDING_CUBEMAPS || binding.binding == ext::vulkan::TextureTable::BINDING_TEXTURES, "set {} is the scene's textures: binding {} is not one of theirs", set, binding.binding );
				descriptorSetLayouts[set] = shared;
				continue;
			}

			descriptorSetLayouts[set] = device.descriptorLayouts.get( device.descriptorAllocator, bindings, bindingFlags, true );
		}

		VkPipelineLayoutCreateInfo pPipelineLayoutCreateInfo = ext::vulkan::initializers::pipelineLayoutCreateInfo(
			descriptorSetLayouts.data(),
			descriptorSetLayouts.size()
		);

		pPipelineLayoutCreateInfo.pushConstantRangeCount = pushConstantRanges.size();
		pPipelineLayoutCreateInfo.pPushConstantRanges = pushConstantRanges.data();
		VK_CHECK_RESULT(vkCreatePipelineLayout(device, &pPipelineLayoutCreateInfo, nullptr, &pipelineLayout));
		VK_REGISTER_HANDLE( pipelineLayout );
	}
	// Compute
	for ( auto* shader : shaders ) {
		if ( shader->descriptor.stage != VK_SHADER_STAGE_COMPUTE_BIT ) continue;

		// Create compute shader pipelines
		VkComputePipelineCreateInfo computePipelineCreateInfo = ext::vulkan::initializers::computePipelineCreateInfo(
			pipelineLayout,
			0
		);
		computePipelineCreateInfo.stage = shader->descriptor;
		const auto createStarted = std::chrono::steady_clock::now();
		LIMEN_MSG_DEBUG_IN(Render, "Creating compute pipeline: {}", shader->filename);
		VK_CHECK_RESULT(vkCreateComputePipelines(device, device.pipelineCache, 1, &computePipelineCreateInfo, nullptr, &pipeline));
		LIMEN_MSG_DEBUG_IN(Render, "Created compute pipeline: {} in {} ms", shader->filename, std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - createStarted ).count());
		VK_REGISTER_HANDLE( pipeline );
	
		return;
	}
	// Graphic
	{
		RenderMode& renderMode = ext::vulkan::getRenderMode( descriptor.renderMode, true );
		//LIMEN_MSG_DEBUG("RenderMode: {} // {}: {}", descriptor.renderMode, renderMode.getName(), renderMode.getType());
		auto& renderTarget = renderMode.getRenderTarget(descriptor.renderTarget);

		VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = ext::vulkan::initializers::pipelineInputAssemblyStateCreateInfo(
			descriptor.topology,
			0,
			VK_FALSE
		);
		VkPipelineRasterizationStateCreateInfo rasterizationState = ext::vulkan::initializers::pipelineRasterizationStateCreateInfo(
			descriptor.fill,
			descriptor.cullMode, //	VK_CULL_MODE_NONE,
			descriptor.frontFace,
			0
		);
		rasterizationState.lineWidth = graphic.descriptor.lineWidth;
		rasterizationState.depthBiasEnable = graphic.descriptor.depth.bias.enable;
		rasterizationState.depthBiasConstantFactor = graphic.descriptor.depth.bias.constant;
		rasterizationState.depthBiasSlopeFactor = graphic.descriptor.depth.bias.slope;
		rasterizationState.depthBiasClamp = graphic.descriptor.depth.bias.clamp;
		// (a triangle covers every pixel it touches, where the device can)
		VkPipelineRasterizationConservativeStateCreateInfoEXT conservativeState = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT };
		if ( descriptor.conservative && device.extensions.enabled.device.count( VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME ) && device.extensions.enabled.device.at( VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME ) ) {
			conservativeState.conservativeRasterizationMode = VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT;
			rasterizationState.pNext = &conservativeState;
		}

		VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
		if ( renderMode.getType() != "Swapchain" ) {
			auto& subpass = renderTarget.passes[descriptor.subpass];
			for ( auto& color : subpass.colors ) {
				auto& attachment = renderTarget.attachments[color.attachment];
				blendAttachmentStates.emplace_back(attachment.blendState);
				samples = std::max(samples, ext::vulkan::sampleCount( attachment.descriptor.samples ));
			}
			// its own blend over the first attachment's (what it draws into)
			if ( descriptor.blend.own && !blendAttachmentStates.empty() ) {
				auto& state = blendAttachmentStates.front();
				state.blendEnable = descriptor.blend.enabled ? VK_TRUE : VK_FALSE;
				state.srcColorBlendFactor = descriptor.blend.srcColorBlendFactor;
				state.dstColorBlendFactor = descriptor.blend.dstColorBlendFactor;
				state.colorBlendOp = descriptor.blend.colorBlendOp;
				state.srcAlphaBlendFactor = descriptor.blend.srcAlphaBlendFactor;
				state.dstAlphaBlendFactor = descriptor.blend.dstAlphaBlendFactor;
				state.alphaBlendOp = descriptor.blend.alphaBlendOp;
			}
			// require blending if independentBlend is not an enabled feature
			if ( device.enabledFeatures.independentBlend == VK_FALSE ) {
				for ( size_t i = 1; i < blendAttachmentStates.size(); ++i ) {
					blendAttachmentStates[i] = blendAttachmentStates[0];
				}
			}
		} else {
			VkPipelineColorBlendAttachmentState blendAttachmentState = ext::vulkan::initializers::pipelineColorBlendAttachmentState(
				descriptor.blend.colorWriteMask,
				descriptor.blend.enabled ? VK_TRUE : VK_FALSE
			);

			if ( descriptor.blend.enabled ) {
				blendAttachmentState.srcColorBlendFactor = descriptor.blend.srcColorBlendFactor;
				blendAttachmentState.dstColorBlendFactor = descriptor.blend.dstColorBlendFactor;
				blendAttachmentState.colorBlendOp = descriptor.blend.colorBlendOp;
				blendAttachmentState.srcAlphaBlendFactor = descriptor.blend.srcAlphaBlendFactor;
				blendAttachmentState.dstAlphaBlendFactor = descriptor.blend.dstAlphaBlendFactor;
				blendAttachmentState.alphaBlendOp = descriptor.blend.alphaBlendOp;
			}
			blendAttachmentStates.emplace_back(blendAttachmentState);
		}

		VkPipelineColorBlendStateCreateInfo colorBlendState = ext::vulkan::initializers::pipelineColorBlendStateCreateInfo(
			blendAttachmentStates.size(),
			blendAttachmentStates.data()
		);
		VkPipelineDepthStencilStateCreateInfo depthStencilState = ext::vulkan::initializers::pipelineDepthStencilStateCreateInfo(
			descriptor.depth.test,
			descriptor.depth.write,
			descriptor.depth.operation
		);
		depthStencilState.minDepthBounds = descriptor.depth.min;
		depthStencilState.maxDepthBounds = descriptor.depth.max;
		VkPipelineViewportStateCreateInfo viewportState = ext::vulkan::initializers::pipelineViewportStateCreateInfo(
			1, 1, 0
		);
		VkPipelineMultisampleStateCreateInfo multisampleState = ext::vulkan::initializers::pipelineMultisampleStateCreateInfo(
			samples,
			0
		);
		// cringe
		if ( samples > 1 && descriptor.renderTarget == 1 ) {
			multisampleState.alphaToCoverageEnable = VK_TRUE;
		}
		if ( samples > 1 && device.features.sampleRateShading ) {
			multisampleState.sampleShadingEnable = VK_TRUE;
			multisampleState.minSampleShading = 0.25f;
		}

		limen::stl::vector<VkDynamicState> dynamicStateEnables = {
			VK_DYNAMIC_STATE_VIEWPORT,
			VK_DYNAMIC_STATE_SCISSOR
		};

		VkPipelineDynamicStateCreateInfo dynamicState = ext::vulkan::initializers::pipelineDynamicStateCreateInfo(
			dynamicStateEnables.data(),
			dynamicStateEnables.size(),
			0
		);

		// Vertex binding description
		size_t vertexBindID = 0;
		size_t vertexLocationID = 0;
		if ( !descriptor.inputs.vertex.attributes.empty() ) {
			for ( auto& attribute : descriptor.inputs.vertex.attributes ) {
				inputBindingDescriptions.emplace_back(ext::vulkan::initializers::vertexInputBindingDescription(
					vertexBindID, // attribute.buffer, 
					attribute.descriptor.size, 
					VK_VERTEX_INPUT_RATE_VERTEX
				));
				attributeDescriptions.emplace_back(ext::vulkan::initializers::vertexInputAttributeDescription(
					vertexBindID,
					vertexLocationID++,
					(VkFormat) attribute.descriptor.format,
					0 // attribute.descriptor.offset
				));
				++vertexBindID;
			}
		}

		VkPipelineVertexInputStateCreateInfo vertexInputState = ext::vulkan::initializers::pipelineVertexInputStateCreateInfo();
		vertexInputState.vertexBindingDescriptionCount = inputBindingDescriptions.size();
		vertexInputState.pVertexBindingDescriptions = inputBindingDescriptions.data();
		vertexInputState.vertexAttributeDescriptionCount = attributeDescriptions.size();
		vertexInputState.pVertexAttributeDescriptions = attributeDescriptions.data();

		for ( auto* shader : shaders ) shaderDescriptors.emplace_back(shader->descriptor);

		VkGraphicsPipelineCreateInfo pipelineCreateInfo = ext::vulkan::initializers::pipelineCreateInfo(
			pipelineLayout,
			renderTarget.renderPass,
			0
		);

		pipelineCreateInfo.pVertexInputState = &vertexInputState;
		pipelineCreateInfo.pInputAssemblyState = &inputAssemblyState;
		pipelineCreateInfo.pRasterizationState = &rasterizationState;
		pipelineCreateInfo.pColorBlendState = &colorBlendState;
		pipelineCreateInfo.pMultisampleState = &multisampleState;
		pipelineCreateInfo.pViewportState = &viewportState;
		pipelineCreateInfo.pDepthStencilState = &depthStencilState;
		pipelineCreateInfo.pDynamicState = &dynamicState;

		pipelineCreateInfo.stageCount = shaderDescriptors.size();
		pipelineCreateInfo.pStages = shaderDescriptors.data();

		pipelineCreateInfo.subpass = descriptor.subpass;

		const auto createStarted = std::chrono::steady_clock::now();
		VK_CHECK_RESULT(vkCreateGraphicsPipelines( device, device.pipelineCache, 1, &pipelineCreateInfo, nullptr, &pipeline));
		if ( const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - createStarted ).count(); 250 < ms ) LIMEN_MSG_DEBUG_IN(Render, "Created graphics pipeline: {} / {} in {} ms", descriptor.renderMode, descriptor.pipeline, ms);
		VK_REGISTER_HANDLE( pipeline );
	}
	return;

PIPELINE_INITIALIZATION_INVALID:
	VK_DEBUG_VALIDATION_MESSAGE("Pipeline initialization invalid, updating next tick...");
	limen::thread::queue( limen::thread::get(limen::thread::mainThreadName), [&]{
		this->initialize( graphic, descriptor );
	});
	return;
}
void ext::vulkan::Pipeline::record( const Graphic& graphic, VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset, uint32_t constant ) const {
	STATIC_THREAD_LOCAL(limen::stl::vector<const Shader*>, shaders);
	graphic.material.getShaders( descriptor.pipeline, shaders );

	// create dynamic offset ranges
	STATIC_THREAD_LOCAL(limen::stl::vector<uint32_t>, dynamicOffsets);

	RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);

	// to-do: properly dispatch the bind point to the pipeline because for some reason it is not
	VkPipelineBindPoint bindPoint = (VkPipelineBindPoint) descriptor.bind.point;

	bool bound = false;
	for ( auto* shader : shaders ) {
		// compute shaders
		if ( shader->descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_COMPUTE ) {
				bound = true;
			} else {
				bindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
				continue;
			}
		// anything else
		} else {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_GRAPHICS ) {
				bound = true;
			} else {
				bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
				continue;
			}
		}

		// automatically bind to our default push constants
		if ( shader->metadata.definitions.pushConstants.count("PushConstant") > 0 ) {
			struct PushConstant {
				uint32_t pass;
				uint32_t draw;
				uint32_t aux;
			} pushConstant = { pass, draw, constant != 0xFFFFFFFFu ? constant : descriptor.aux };
			vkCmdPushConstants( commandBuffer, pipelineLayout, shader->descriptor.stage, 0, sizeof(pushConstant), &pushConstant );
		} else if ( !shader->pushConstants.empty() ) {
			auto& pushConstant = shader->pushConstants.front();
			size_t size = pushConstant.size();
			void* data = pushConstant.data().data;
			if ( size && data ) {
				vkCmdPushConstants( commandBuffer, pipelineLayout, shader->descriptor.stage, 0, size, data );
			}
		}
	}

	vkCmdBindPipeline(commandBuffer, bindPoint, pipeline);
}
void ext::vulkan::Pipeline::destroy() {
	if ( aliased ) return;

/*
	if ( descriptorPool != VK_NULL_HANDLE) {
		vkDestroyDescriptorPool( *device, descriptorPool, nullptr );
		VK_UNREGISTER_HANDLE( descriptorPool );
		descriptorPool = VK_NULL_HANDLE;
	}
*/
	if ( pipeline != VK_NULL_HANDLE ) {
		vkDestroyPipeline( *device, pipeline, nullptr );
		VK_UNREGISTER_HANDLE( pipeline );
		pipeline = VK_NULL_HANDLE;
	}
	if ( pipelineLayout != VK_NULL_HANDLE ) {
		vkDestroyPipelineLayout( *device, pipelineLayout, nullptr );
		VK_UNREGISTER_HANDLE( pipelineLayout );
		pipelineLayout = VK_NULL_HANDLE;
	}
	descriptorSetLayouts.clear(); // the layouts are the device's, and shared

	ext::vulkan::Buffers::destroy();

//	if ( settings::experimental::dedicatedThread ) ext::vulkan::states::rebuild = true;
/*
	if ( ext::vulkan::hasRenderMode(descriptor.renderMode, true) ) {
		RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);
		renderMode.rebuild = true;
	}
*/
}

ext::vulkan::Pipeline& ext::vulkan::Graphic::initializePipeline( const GraphicDescriptor& descriptor ) {
	Pipeline* pointer = nullptr;
	{
		std::unique_lock<std::shared_mutex> lock( graphicdetail::pipelineMapMutex );
		pointer = &pipelines[descriptor];
	}
	auto& pipeline = *pointer;
#if USE_SHARED_PIPELINES
	if ( pipeline.pipeline == VK_NULL_HANDLE ) {
		// build the real pipeline once, then keep an aliased copy, same handles, never destroyed here
		size_t key = sharedPipelineKey( *this, descriptor );
		Pipeline* sharedPointer = nullptr;
		std::mutex* entryMutex = nullptr;
		{
			std::lock_guard<std::mutex> lock( ::sharedPipelineMutex );
			sharedPointer = &Pipeline::pipelines[key];
			entryMutex = &::sharedPipelineEntryMutexes[key];
		}
		auto& shared = *sharedPointer;
		std::lock_guard<std::mutex> entryLock( *entryMutex );
		shared.initialize( *this, descriptor );
		pipeline = shared;
		pipeline.aliased = true;
		pipeline.descriptor = descriptor;
	}
#else
	pipeline.initialize(*this, descriptor);
#endif
	return pipeline;
}

#endif
