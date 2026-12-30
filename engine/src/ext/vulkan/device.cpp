#if LIMEN_USE_VULKAN
#include <limen/utils/debug/profile.h>

#include <mutex>
#include <limen/engine/scene/settings.h>
#include <limen/engine/settings/settings.h>

namespace {
	std::mutex checkpointMutex;
}
#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/async.h>
#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/utils/window/window.h>
#include <limen/engine/ext.h>
#include <limen/utils/string/ext.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/memory/memcpy.h>

#include <set>
#include <map>

#include <limen/ext/json/json.h>

PFN_vkCmdSetCheckpointNV ext::vulkan::vkCmdSetCheckpointNV = NULL; // = reinterpret_cast<PFN_vkCreateRayTracingPipelinesKHR>(vkGetDeviceProcAddr(device, "vkCreateRayTracingPipelinesKHR"));
PFN_vkGetQueueCheckpointDataNV ext::vulkan::vkGetQueueCheckpointDataNV = NULL; // = reinterpret_cast<PFN_vkCreateRayTracingPipelinesKHR>(vkGetDeviceProcAddr(device, "vkCreateRayTracingPipelinesKHR"));

namespace {
	struct DeviceInfo {
		VkPhysicalDevice handle = VK_NULL_HANDLE;
		VkPhysicalDeviceProperties properties;
		VkPhysicalDeviceFeatures features;
		size_t score;
	};

	::DeviceInfo rate( ext::vulkan::Device& device, VkPhysicalDevice handle ) {
		::DeviceInfo deviceInfo{ .handle = handle };

		auto& physicalDevice = deviceInfo.handle;
		auto& deviceProperties = deviceInfo.properties;
		auto& deviceFeatures = deviceInfo.features;
		auto& score = deviceInfo.score;

		vkGetPhysicalDeviceProperties(physicalDevice, &deviceProperties);
		vkGetPhysicalDeviceFeatures(physicalDevice, &deviceFeatures);

		// Discrete GPUs have a significant performance advantage
		if (deviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score += 1000000000000;
		{
			score += deviceProperties.limits.maxImageDimension1D;
			score += deviceProperties.limits.maxImageDimension2D;
			score += deviceProperties.limits.maxImageDimension3D;
			score += deviceProperties.limits.maxImageDimensionCube;
			score += deviceProperties.limits.maxImageArrayLayers;
			score += deviceProperties.limits.maxTexelBufferElements;
			score += deviceProperties.limits.maxUniformBufferRange;
			score += deviceProperties.limits.maxStorageBufferRange;
			score += deviceProperties.limits.maxPushConstantsSize;
			score += deviceProperties.limits.maxMemoryAllocationCount;
			score += deviceProperties.limits.maxSamplerAllocationCount;
			score += deviceProperties.limits.bufferImageGranularity;
			score += deviceProperties.limits.sparseAddressSpaceSize;
			score += deviceProperties.limits.maxBoundDescriptorSets;
			score += deviceProperties.limits.maxPerStageDescriptorSamplers;
			score += deviceProperties.limits.maxPerStageDescriptorUniformBuffers;
			score += deviceProperties.limits.maxPerStageDescriptorStorageBuffers;
			score += deviceProperties.limits.maxPerStageDescriptorSampledImages;
			score += deviceProperties.limits.maxPerStageDescriptorStorageImages;
			score += deviceProperties.limits.maxPerStageDescriptorInputAttachments;
			score += deviceProperties.limits.maxPerStageResources;
			score += deviceProperties.limits.maxDescriptorSetSamplers;
			score += deviceProperties.limits.maxDescriptorSetUniformBuffers;
			score += deviceProperties.limits.maxDescriptorSetUniformBuffersDynamic;
			score += deviceProperties.limits.maxDescriptorSetStorageBuffers;
			score += deviceProperties.limits.maxDescriptorSetStorageBuffersDynamic;
			score += deviceProperties.limits.maxDescriptorSetSampledImages;
			score += deviceProperties.limits.maxDescriptorSetStorageImages;
			score += deviceProperties.limits.maxDescriptorSetInputAttachments;
			score += deviceProperties.limits.maxVertexInputAttributes;
			score += deviceProperties.limits.maxVertexInputBindings;
			score += deviceProperties.limits.maxVertexInputAttributeOffset;
			score += deviceProperties.limits.maxVertexInputBindingStride;
			score += deviceProperties.limits.maxVertexOutputComponents;
			score += deviceProperties.limits.maxTessellationGenerationLevel;
			score += deviceProperties.limits.maxTessellationPatchSize;
			score += deviceProperties.limits.maxTessellationControlPerVertexInputComponents;
			score += deviceProperties.limits.maxTessellationControlPerVertexOutputComponents;
			score += deviceProperties.limits.maxTessellationControlPerPatchOutputComponents;
			score += deviceProperties.limits.maxTessellationControlTotalOutputComponents;
			score += deviceProperties.limits.maxTessellationEvaluationInputComponents;
			score += deviceProperties.limits.maxTessellationEvaluationOutputComponents;
			score += deviceProperties.limits.maxGeometryShaderInvocations;
			score += deviceProperties.limits.maxGeometryInputComponents;
			score += deviceProperties.limits.maxGeometryOutputComponents;
			score += deviceProperties.limits.maxGeometryOutputVertices;
			score += deviceProperties.limits.maxGeometryTotalOutputComponents;
			score += deviceProperties.limits.maxFragmentInputComponents;
			score += deviceProperties.limits.maxFragmentOutputAttachments;
			score += deviceProperties.limits.maxFragmentDualSrcAttachments;
			score += deviceProperties.limits.maxFragmentCombinedOutputResources;
			score += deviceProperties.limits.maxComputeSharedMemorySize;
			score += deviceProperties.limits.maxComputeWorkGroupInvocations;
			score += deviceProperties.limits.subPixelPrecisionBits;
			score += deviceProperties.limits.subTexelPrecisionBits;
			score += deviceProperties.limits.mipmapPrecisionBits;
			score += deviceProperties.limits.maxDrawIndexedIndexValue;
			score += deviceProperties.limits.maxDrawIndirectCount;
			score += deviceProperties.limits.maxSamplerLodBias;
			score += deviceProperties.limits.maxSamplerAnisotropy;
			score += deviceProperties.limits.maxViewports;
			score += deviceProperties.limits.viewportSubPixelBits;
			score += deviceProperties.limits.minMemoryMapAlignment;
			score += deviceProperties.limits.minTexelBufferOffsetAlignment;
			score += deviceProperties.limits.minUniformBufferOffsetAlignment;
			score += deviceProperties.limits.minStorageBufferOffsetAlignment;
			score += deviceProperties.limits.minTexelOffset;
			score += deviceProperties.limits.maxTexelOffset;
			score += deviceProperties.limits.minTexelGatherOffset;
			score += deviceProperties.limits.maxTexelGatherOffset;
			score += deviceProperties.limits.minInterpolationOffset;
			score += deviceProperties.limits.maxInterpolationOffset;
			score += deviceProperties.limits.subPixelInterpolationOffsetBits;
			score += deviceProperties.limits.maxFramebufferWidth;
			score += deviceProperties.limits.maxFramebufferHeight;
			score += deviceProperties.limits.maxFramebufferLayers;
			score += deviceProperties.limits.framebufferColorSampleCounts;
			score += deviceProperties.limits.framebufferDepthSampleCounts;
			score += deviceProperties.limits.framebufferStencilSampleCounts;
			score += deviceProperties.limits.framebufferNoAttachmentsSampleCounts;
			score += deviceProperties.limits.maxColorAttachments;
			score += deviceProperties.limits.sampledImageColorSampleCounts;
			score += deviceProperties.limits.sampledImageIntegerSampleCounts;
			score += deviceProperties.limits.sampledImageDepthSampleCounts;
			score += deviceProperties.limits.sampledImageStencilSampleCounts;
			score += deviceProperties.limits.storageImageSampleCounts;
			score += deviceProperties.limits.maxSampleMaskWords;
			score += deviceProperties.limits.timestampComputeAndGraphics;
			score += deviceProperties.limits.timestampPeriod;
			score += deviceProperties.limits.maxClipDistances;
			score += deviceProperties.limits.maxCullDistances;
			score += deviceProperties.limits.maxCombinedClipAndCullDistances;
			score += deviceProperties.limits.discreteQueuePriorities;
			score += deviceProperties.limits.pointSizeGranularity;
			score += deviceProperties.limits.lineWidthGranularity;
			score += deviceProperties.limits.strictLines;
			score += deviceProperties.limits.standardSampleLocations;
			score += deviceProperties.limits.optimalBufferCopyOffsetAlignment;
			score += deviceProperties.limits.optimalBufferCopyRowPitchAlignment;
			score += deviceProperties.limits.nonCoherentAtomSize;
		}
		// Application can't function without geometry shaders
		if ( !deviceFeatures.geometryShader ) return deviceInfo;
		//
		{
			const limen::stl::vector<limen::stl::string> deviceExtensions = {
				VK_KHR_SWAPCHAIN_EXTENSION_NAME
			};
			uint32_t extensionCount;
			vkEnumerateDeviceExtensionProperties( physicalDevice, nullptr, &extensionCount, nullptr );
			limen::stl::vector<VkExtensionProperties> availableExtensions( extensionCount );
			vkEnumerateDeviceExtensionProperties( physicalDevice, nullptr, &extensionCount, availableExtensions.data() );
			std::set<limen::stl::string> requiredExtensions( deviceExtensions.begin(), deviceExtensions.end() );

			for ( const auto& extension : availableExtensions )
				requiredExtensions.erase( extension.extensionName );

			if ( !requiredExtensions.empty() ) return deviceInfo;
		}
		//
		{
			if ( device.surfaceless ) return deviceInfo;

			VkSurfaceCapabilitiesKHR capabilities;
			limen::stl::vector<VkSurfaceFormatKHR> formats;
			limen::stl::vector<VkPresentModeKHR> presentModes;

			vkGetPhysicalDeviceSurfaceCapabilitiesKHR( physicalDevice, device.surface, &capabilities );

			uint32_t formatCount;
			vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, device.surface, &formatCount, nullptr);
			if ( formatCount != 0 ) {
				formats.resize( formatCount );
				vkGetPhysicalDeviceSurfaceFormatsKHR( physicalDevice, device.surface, &formatCount, formats.data() );
			}
			uint32_t presentModeCount;
			vkGetPhysicalDeviceSurfacePresentModesKHR( physicalDevice, device.surface, &presentModeCount, nullptr );
			if ( presentModeCount != 0 ) {
				presentModes.resize(presentModeCount);
				vkGetPhysicalDeviceSurfacePresentModesKHR( physicalDevice, device.surface, &presentModeCount, presentModes.data() );
			}
			if ( formats.empty() || presentModes.empty() ) return deviceInfo;
		}
		return deviceInfo;
	}

#if LIMEN_USE_OPENVR
	void VRInstanceExtensions( limen::stl::vector<limen::stl::string>& requested ) {
		if ( !vr::VRCompositor() ) return;
		int32_t nBufferSize = vr::VRCompositor()->GetVulkanInstanceExtensionsRequired( nullptr, 0 );
		if ( nBufferSize < 0 ) return;
		char pExtensionStr[nBufferSize];
		pExtensionStr[0] = 0;
		vr::VRCompositor()->GetVulkanInstanceExtensionsRequired( pExtensionStr, nBufferSize );
		limen::stl::vector<limen::stl::string> extensions = limen::string::split( pExtensionStr, " " );
		for ( auto& str : extensions ) {
			requested.emplace_back(str);
		}
		// requested.insert( requested.end(), extensions.begin(), extensions.end() );
	}
	void VRDeviceExtensions( VkPhysicalDevice_T* physicalDevice, limen::stl::vector<limen::stl::string>& requested ) {
		if ( !vr::VRCompositor() ) return;
		int32_t nBufferSize = vr::VRCompositor()->GetVulkanDeviceExtensionsRequired( physicalDevice, nullptr, 0 );
		if ( nBufferSize < 0 ) return;
		char pExtensionStr[nBufferSize];
		pExtensionStr[0] = 0;
		vr::VRCompositor()->GetVulkanDeviceExtensionsRequired( physicalDevice , pExtensionStr, nBufferSize );
		limen::stl::vector<limen::stl::string> extensions = limen::string::split( pExtensionStr, " " );
		for ( auto& str : extensions ) requested.emplace_back(str);
		// requested.insert( requested.end(), extensions.begin(), extensions.end() );
	}
#endif
	void validateRequestedExtensions( const limen::stl::vector<VkExtensionProperties>& extensionProperties, const limen::stl::vector<limen::stl::string>& requestedExtensions, limen::stl::vector<limen::stl::string>& supportedExtensions ) {
		for ( auto& requestedExtension : requestedExtensions ) {
			bool found = false;
			for ( auto& extensionProperty : extensionProperties ) {
				limen::stl::string extensionName = extensionProperty.extensionName;
				if ( requestedExtension != extensionName ) continue;
				if ( std::find( supportedExtensions.begin(), supportedExtensions.end(), extensionName ) != supportedExtensions.end() ) {
					found = true;
					break;
				}
				if ( found ) break;
				found = true;
				supportedExtensions.emplace_back( extensionName );
				break;
			}
			if ( !found ) LIMEN_MSG_ERROR("Vulkan missing requested extension: {}", requestedExtension);
		}
	}

	void enableRequestedDeviceFeatures( ext::vulkan::Device& device ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		if ( feature == #NAME ) {\
			if ( device.features.NAME == VK_TRUE ) {\
				device.enabledFeatures.NAME = true;\
				VK_VALIDATION_MESSAGE("Enabled feature: {}", feature);\
			} else VK_VALIDATION_MESSAGE("Failed to enable feature: {}", feature);\
		}

		for ( auto& feature : ext::vulkan::settings::requested::deviceFeatures ) {
			CHECK_FEATURE(robustBufferAccess);
			CHECK_FEATURE(fullDrawIndexUint32);
			CHECK_FEATURE(imageCubeArray);
			CHECK_FEATURE(independentBlend);
			CHECK_FEATURE(geometryShader);
			CHECK_FEATURE(tessellationShader);
			CHECK_FEATURE(sampleRateShading);
			CHECK_FEATURE(dualSrcBlend);
			CHECK_FEATURE(logicOp);
			CHECK_FEATURE(multiDrawIndirect);
			CHECK_FEATURE(drawIndirectFirstInstance);
			CHECK_FEATURE(depthClamp);
			CHECK_FEATURE(depthBiasClamp);
			CHECK_FEATURE(fillModeNonSolid);
			CHECK_FEATURE(depthBounds);
			CHECK_FEATURE(wideLines);
			CHECK_FEATURE(largePoints);
			CHECK_FEATURE(alphaToOne);
			CHECK_FEATURE(multiViewport);
			CHECK_FEATURE(samplerAnisotropy);
			CHECK_FEATURE(textureCompressionETC2);
			CHECK_FEATURE(textureCompressionASTC_LDR);
			CHECK_FEATURE(textureCompressionBC);
			CHECK_FEATURE(occlusionQueryPrecise);
			CHECK_FEATURE(pipelineStatisticsQuery);
			CHECK_FEATURE(vertexPipelineStoresAndAtomics);
			CHECK_FEATURE(fragmentStoresAndAtomics);
			CHECK_FEATURE(shaderTessellationAndGeometryPointSize);
			CHECK_FEATURE(shaderImageGatherExtended);
			CHECK_FEATURE(shaderStorageImageExtendedFormats);
			CHECK_FEATURE(shaderStorageImageMultisample);
			CHECK_FEATURE(shaderStorageImageReadWithoutFormat);
			CHECK_FEATURE(shaderStorageImageWriteWithoutFormat);
			CHECK_FEATURE(shaderUniformBufferArrayDynamicIndexing);
			CHECK_FEATURE(shaderSampledImageArrayDynamicIndexing);
			CHECK_FEATURE(shaderStorageBufferArrayDynamicIndexing);
			CHECK_FEATURE(shaderStorageImageArrayDynamicIndexing);
			CHECK_FEATURE(shaderClipDistance);
			CHECK_FEATURE(shaderCullDistance);
			CHECK_FEATURE(shaderFloat64);
			CHECK_FEATURE(shaderInt64);
			CHECK_FEATURE(shaderInt16);
			CHECK_FEATURE(shaderResourceResidency);
			CHECK_FEATURE(shaderResourceMinLod);
			CHECK_FEATURE(sparseBinding);
			CHECK_FEATURE(sparseResidencyBuffer);
			CHECK_FEATURE(sparseResidencyImage2D);
			CHECK_FEATURE(sparseResidencyImage3D);
			CHECK_FEATURE(sparseResidency2Samples);
			CHECK_FEATURE(sparseResidency4Samples);
			CHECK_FEATURE(sparseResidency8Samples);
			CHECK_FEATURE(sparseResidency16Samples);
			CHECK_FEATURE(sparseResidencyAliased);
			CHECK_FEATURE(variableMultisampleRate);
			CHECK_FEATURE(inheritedQueries);
		}
	#undef CHECK_FEATURE

	#define CHECK_FEATURE2( NAME )\
		if ( feature == #NAME ) {\
			if ( device.features2.NAME == VK_TRUE ) {\
				device.enabledFeatures2.NAME = true;\
				VK_VALIDATION_MESSAGE("Enabled feature: {}", feature);\
			} else VK_VALIDATION_MESSAGE("Failed to enable feature: {}", feature);\
		}
	#undef CHECK_FEATURE2
	}
	ext::json::Value retrieveDeviceFeatures( ext::vulkan::Device& device ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		json[#NAME]["supported"] = device.features.NAME;\
		json[#NAME]["enabled"] = device.enabledFeatures.NAME;

		CHECK_FEATURE(robustBufferAccess);
		CHECK_FEATURE(fullDrawIndexUint32);
		CHECK_FEATURE(imageCubeArray);
		CHECK_FEATURE(independentBlend);
		CHECK_FEATURE(geometryShader);
		CHECK_FEATURE(tessellationShader);
		CHECK_FEATURE(sampleRateShading);
		CHECK_FEATURE(dualSrcBlend);
		CHECK_FEATURE(logicOp);
		CHECK_FEATURE(multiDrawIndirect);
		CHECK_FEATURE(drawIndirectFirstInstance);
		CHECK_FEATURE(depthClamp);
		CHECK_FEATURE(depthBiasClamp);
		CHECK_FEATURE(fillModeNonSolid);
		CHECK_FEATURE(depthBounds);
		CHECK_FEATURE(wideLines);
		CHECK_FEATURE(largePoints);
		CHECK_FEATURE(alphaToOne);
		CHECK_FEATURE(multiViewport);
		CHECK_FEATURE(samplerAnisotropy);
		CHECK_FEATURE(textureCompressionETC2);
		CHECK_FEATURE(textureCompressionASTC_LDR);
		CHECK_FEATURE(textureCompressionBC);
		CHECK_FEATURE(occlusionQueryPrecise);
		CHECK_FEATURE(pipelineStatisticsQuery);
		CHECK_FEATURE(vertexPipelineStoresAndAtomics);
		CHECK_FEATURE(fragmentStoresAndAtomics);
		CHECK_FEATURE(shaderTessellationAndGeometryPointSize);
		CHECK_FEATURE(shaderImageGatherExtended);
		CHECK_FEATURE(shaderStorageImageExtendedFormats);
		CHECK_FEATURE(shaderStorageImageMultisample);
		CHECK_FEATURE(shaderStorageImageReadWithoutFormat);
		CHECK_FEATURE(shaderStorageImageWriteWithoutFormat);
		CHECK_FEATURE(shaderUniformBufferArrayDynamicIndexing);
		CHECK_FEATURE(shaderSampledImageArrayDynamicIndexing);
		CHECK_FEATURE(shaderStorageBufferArrayDynamicIndexing);
		CHECK_FEATURE(shaderStorageImageArrayDynamicIndexing);
		CHECK_FEATURE(shaderClipDistance);
		CHECK_FEATURE(shaderCullDistance);
		CHECK_FEATURE(shaderFloat64);
		CHECK_FEATURE(shaderInt64);
		CHECK_FEATURE(shaderInt16);
		CHECK_FEATURE(shaderResourceResidency);
		CHECK_FEATURE(shaderResourceMinLod);
		CHECK_FEATURE(sparseBinding);
		CHECK_FEATURE(sparseResidencyBuffer);
		CHECK_FEATURE(sparseResidencyImage2D);
		CHECK_FEATURE(sparseResidencyImage3D);
		CHECK_FEATURE(sparseResidency2Samples);
		CHECK_FEATURE(sparseResidency4Samples);
		CHECK_FEATURE(sparseResidency8Samples);
		CHECK_FEATURE(sparseResidency16Samples);
		CHECK_FEATURE(sparseResidencyAliased);
		CHECK_FEATURE(variableMultisampleRate);
		CHECK_FEATURE(inheritedQueries);
	#undef CHECK_FEATURE

	#define CHECK_FEATURE2( NAME )\
		json[#NAME]["supported"] = device.features2.NAME;\
		json[#NAME]["enabled"] = device.enabledFeatures2.NAME;
	#undef CHECK_FEATURE2

		return json;
	}

	void enableRequestedDeviceFeatures11( VkPhysicalDeviceVulkan11Features& features, VkPhysicalDeviceVulkan11Features& enabledFeatures ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		if ( feature == #NAME ) {\
			if ( features.NAME == VK_TRUE ) {\
				enabledFeatures.NAME = true;\
				VK_VALIDATION_MESSAGE("Enabled feature: {}", feature);\
			} else VK_VALIDATION_MESSAGE("Failed to enable feature: {}", feature);\
		}

		for ( auto& feature : ext::vulkan::settings::requested::deviceFeatures ) {
			CHECK_FEATURE(storageBuffer16BitAccess);
			CHECK_FEATURE(uniformAndStorageBuffer16BitAccess);
			CHECK_FEATURE(storagePushConstant16);
			CHECK_FEATURE(storageInputOutput16);
			CHECK_FEATURE(multiview);
			CHECK_FEATURE(multiviewGeometryShader);
			CHECK_FEATURE(multiviewTessellationShader);
			CHECK_FEATURE(variablePointersStorageBuffer);
			CHECK_FEATURE(variablePointers);
			CHECK_FEATURE(protectedMemory);
			CHECK_FEATURE(samplerYcbcrConversion);
			CHECK_FEATURE(shaderDrawParameters);
		}
	#undef CHECK_FEATURE
	}

	ext::json::Value retrieveDeviceFeatures11( ext::vulkan::Device& device, VkPhysicalDeviceVulkan11Features& features, VkPhysicalDeviceVulkan11Features& enabledFeatures ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		json[#NAME]["supported"] = features.NAME;\
		json[#NAME]["enabled"] = enabledFeatures.NAME;

		CHECK_FEATURE(storageBuffer16BitAccess);
		CHECK_FEATURE(uniformAndStorageBuffer16BitAccess);
		CHECK_FEATURE(storagePushConstant16);
		CHECK_FEATURE(storageInputOutput16);
		CHECK_FEATURE(multiview);
		CHECK_FEATURE(multiviewGeometryShader);
		CHECK_FEATURE(multiviewTessellationShader);
		CHECK_FEATURE(variablePointersStorageBuffer);
		CHECK_FEATURE(variablePointers);
		CHECK_FEATURE(protectedMemory);
		CHECK_FEATURE(samplerYcbcrConversion);
		CHECK_FEATURE(shaderDrawParameters);
	#undef CHECK_FEATURE

		return json;
	}

	void enableRequestedDeviceFeatures12( VkPhysicalDeviceVulkan12Features& features, VkPhysicalDeviceVulkan12Features& enabledFeatures ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		if ( feature == #NAME ) {\
			if ( features.NAME == VK_TRUE ) {\
				enabledFeatures.NAME = true;\
				VK_VALIDATION_MESSAGE("Enabled feature: {}", feature);\
			} else VK_VALIDATION_MESSAGE("Failed to enable feature: {}", feature);\
		}

		for ( auto& feature : ext::vulkan::settings::requested::deviceFeatures ) {
			CHECK_FEATURE(samplerMirrorClampToEdge);
			CHECK_FEATURE(drawIndirectCount);
			CHECK_FEATURE(storageBuffer8BitAccess);
			CHECK_FEATURE(uniformAndStorageBuffer8BitAccess);
			CHECK_FEATURE(storagePushConstant8);
			CHECK_FEATURE(shaderBufferInt64Atomics);
			CHECK_FEATURE(shaderSharedInt64Atomics);
			CHECK_FEATURE(shaderFloat16);
			CHECK_FEATURE(shaderInt8);
			CHECK_FEATURE(descriptorIndexing);
			CHECK_FEATURE(shaderInputAttachmentArrayDynamicIndexing);
			CHECK_FEATURE(shaderUniformTexelBufferArrayDynamicIndexing);
			CHECK_FEATURE(shaderStorageTexelBufferArrayDynamicIndexing);
			CHECK_FEATURE(shaderUniformBufferArrayNonUniformIndexing);
			CHECK_FEATURE(shaderSampledImageArrayNonUniformIndexing);
			CHECK_FEATURE(shaderStorageBufferArrayNonUniformIndexing);
			CHECK_FEATURE(shaderStorageImageArrayNonUniformIndexing);
			CHECK_FEATURE(shaderInputAttachmentArrayNonUniformIndexing);
			CHECK_FEATURE(shaderUniformTexelBufferArrayNonUniformIndexing);
			CHECK_FEATURE(shaderStorageTexelBufferArrayNonUniformIndexing);
			CHECK_FEATURE(descriptorBindingUniformBufferUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingSampledImageUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingStorageImageUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingStorageBufferUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingUniformTexelBufferUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingStorageTexelBufferUpdateAfterBind);
			CHECK_FEATURE(descriptorBindingUpdateUnusedWhilePending);
			CHECK_FEATURE(descriptorBindingPartiallyBound);
			CHECK_FEATURE(descriptorBindingVariableDescriptorCount);
			CHECK_FEATURE(runtimeDescriptorArray);
			CHECK_FEATURE(samplerFilterMinmax);
			CHECK_FEATURE(scalarBlockLayout);
			CHECK_FEATURE(imagelessFramebuffer);
			CHECK_FEATURE(uniformBufferStandardLayout);
			CHECK_FEATURE(shaderSubgroupExtendedTypes);
			CHECK_FEATURE(separateDepthStencilLayouts);
			CHECK_FEATURE(hostQueryReset);
			CHECK_FEATURE(timelineSemaphore);
			CHECK_FEATURE(bufferDeviceAddress);
			CHECK_FEATURE(bufferDeviceAddressCaptureReplay);
			CHECK_FEATURE(bufferDeviceAddressMultiDevice);
			CHECK_FEATURE(vulkanMemoryModel);
			CHECK_FEATURE(vulkanMemoryModelDeviceScope);
			CHECK_FEATURE(vulkanMemoryModelAvailabilityVisibilityChains);
			CHECK_FEATURE(shaderOutputViewportIndex);
			CHECK_FEATURE(shaderOutputLayer);
			CHECK_FEATURE(subgroupBroadcastDynamicId);
		}
	#undef CHECK_FEATURE

	#define CHECK_FEATURE2( NAME )\
		if ( feature == #NAME ) {\
			if ( device.features2.NAME == VK_TRUE ) {\
				device.enabledFeatures2.NAME = true;\
				VK_VALIDATION_MESSAGE("Enabled feature: {}", feature);\
			} else VK_VALIDATION_MESSAGE("Failed to enable feature: {}", feature);\
		}
	#undef CHECK_FEATURE2
	}
	ext::json::Value retrieveDeviceFeatures12( ext::vulkan::Device& device, VkPhysicalDeviceVulkan12Features& features, VkPhysicalDeviceVulkan12Features& enabledFeatures ) {
		ext::json::Value json;

	#define CHECK_FEATURE( NAME )\
		json[#NAME]["supported"] = features.NAME;\
		json[#NAME]["enabled"] = enabledFeatures.NAME;

		CHECK_FEATURE(samplerMirrorClampToEdge);
		CHECK_FEATURE(drawIndirectCount);
		CHECK_FEATURE(storageBuffer8BitAccess);
		CHECK_FEATURE(uniformAndStorageBuffer8BitAccess);
		CHECK_FEATURE(storagePushConstant8);
		CHECK_FEATURE(shaderBufferInt64Atomics);
		CHECK_FEATURE(shaderSharedInt64Atomics);
		CHECK_FEATURE(shaderFloat16);
		CHECK_FEATURE(shaderInt8);
		CHECK_FEATURE(descriptorIndexing);
		CHECK_FEATURE(shaderInputAttachmentArrayDynamicIndexing);
		CHECK_FEATURE(shaderUniformTexelBufferArrayDynamicIndexing);
		CHECK_FEATURE(shaderStorageTexelBufferArrayDynamicIndexing);
		CHECK_FEATURE(shaderUniformBufferArrayNonUniformIndexing);
		CHECK_FEATURE(shaderSampledImageArrayNonUniformIndexing);
		CHECK_FEATURE(shaderStorageBufferArrayNonUniformIndexing);
		CHECK_FEATURE(shaderStorageImageArrayNonUniformIndexing);
		CHECK_FEATURE(shaderInputAttachmentArrayNonUniformIndexing);
		CHECK_FEATURE(shaderUniformTexelBufferArrayNonUniformIndexing);
		CHECK_FEATURE(shaderStorageTexelBufferArrayNonUniformIndexing);
		CHECK_FEATURE(descriptorBindingUniformBufferUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingSampledImageUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingStorageImageUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingStorageBufferUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingUniformTexelBufferUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingStorageTexelBufferUpdateAfterBind);
		CHECK_FEATURE(descriptorBindingUpdateUnusedWhilePending);
		CHECK_FEATURE(descriptorBindingPartiallyBound);
		CHECK_FEATURE(descriptorBindingVariableDescriptorCount);
		CHECK_FEATURE(runtimeDescriptorArray);
		CHECK_FEATURE(samplerFilterMinmax);
		CHECK_FEATURE(scalarBlockLayout);
		CHECK_FEATURE(imagelessFramebuffer);
		CHECK_FEATURE(uniformBufferStandardLayout);
		CHECK_FEATURE(shaderSubgroupExtendedTypes);
		CHECK_FEATURE(separateDepthStencilLayouts);
		CHECK_FEATURE(hostQueryReset);
		CHECK_FEATURE(timelineSemaphore);
		CHECK_FEATURE(bufferDeviceAddress);
		CHECK_FEATURE(bufferDeviceAddressCaptureReplay);
		CHECK_FEATURE(bufferDeviceAddressMultiDevice);
		CHECK_FEATURE(vulkanMemoryModel);
		CHECK_FEATURE(vulkanMemoryModelDeviceScope);
		CHECK_FEATURE(vulkanMemoryModelAvailabilityVisibilityChains);
		CHECK_FEATURE(shaderOutputViewportIndex);
		CHECK_FEATURE(shaderOutputLayer);
		CHECK_FEATURE(subgroupBroadcastDynamicId);
	#undef CHECK_FEATURE

	#define CHECK_FEATURE2( NAME )\
		json[#NAME]["supported"] = device.features2.NAME;\
		json[#NAME]["enabled"] = device.enabledFeatures2.NAME;
	#undef CHECK_FEATURE2

		return json;
	}
}

uint32_t ext::vulkan::Device::getQueueFamilyIndex( VkQueueFlagBits queueFlags ) {
	if ( queueFlags & VK_QUEUE_COMPUTE_BIT ) {
		for ( uint32_t i = 0; i < static_cast<uint32_t>(queueFamilyProperties.size()); ++i ) {
			if ( 
				(queueFamilyProperties[i].queueFlags & queueFlags) &&
				((queueFamilyProperties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
			)
				return i;
		}
	}
	if ( queueFlags & VK_QUEUE_TRANSFER_BIT ) {
		for ( uint32_t i = 0; i < static_cast<uint32_t>(queueFamilyProperties.size()); ++i ) {
			if (
				(queueFamilyProperties[i].queueFlags & queueFlags) && 
				((queueFamilyProperties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) && 
				((queueFamilyProperties[i].queueFlags & VK_QUEUE_COMPUTE_BIT) == 0)
			)
				return i;
		}
	}
	for ( uint32_t i = 0; i < static_cast<uint32_t>(queueFamilyProperties.size()); ++i ) {
		if ( queueFamilyProperties[i].queueFlags & queueFlags )
			return i;
	}
	LIMEN_EXCEPTION("Vulkan error: could not find a matching queue family index");
}
uint32_t ext::vulkan::Device::getMemoryType( uint32_t typeBits, VkMemoryPropertyFlags properties, VkBool32 *memTypeFound ) {
	for ( uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i ) {
		if ( (typeBits & 1) == 1 ) {
			if ( (memoryProperties.memoryTypes[i].propertyFlags & properties) == properties ) {
				if ( memTypeFound ) *memTypeFound = true;
				return i;
			}
		}
		typeBits >>= 1;
	}
	if ( memTypeFound ) {
		*memTypeFound = false;
		return 0;
	}
	LIMEN_EXCEPTION("Vulkan error: could not find a matching memory type");
}

VkCommandBuffer ext::vulkan::Device::createCommandBuffer( VkCommandBufferLevel level, QueueEnum queue, bool begin, bool singleton ){
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	{
		auto& pool = this->reusable.commandBuffers[queue][limen::thread::current_id()];
		if ( !pool.empty() ) {
			commandBuffer = pool.top();
			pool.pop();
			// pooled command buffers are returned in the recorded state, they must be reset before re-recording
			vkResetCommandBuffer( commandBuffer, 0 );
		}
	}
	if ( commandBuffer == VK_NULL_HANDLE ) {
		auto pool = getCommandPool( queue );
		auto lock = this->lockPool( pool );
		VkCommandBufferAllocateInfo cmdBufAllocateInfo = ext::vulkan::initializers::commandBufferAllocateInfo( pool, level, 1 );
		VK_CHECK_RESULT( vkAllocateCommandBuffers( logicalDevice, &cmdBufAllocateInfo, &commandBuffer ) );
	}

	// If requested, also start recording for the new command buffer
	if ( begin ) {
		VkCommandBufferBeginInfo cmdBufInfo = ext::vulkan::initializers::commandBufferBeginInfo();
		if ( singleton ) cmdBufInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

		VK_CHECK_RESULT( vkBeginCommandBuffer( commandBuffer, &cmdBufInfo ) );
		LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "begin" );
	}
	return commandBuffer;
}
void ext::vulkan::Device::flushCommandBuffer( VkCommandBuffer commandBuffer, QueueEnum queueType, bool immediate ) {
	if ( commandBuffer == VK_NULL_HANDLE ) return;

	LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "end" );
	VK_CHECK_RESULT( vkEndCommandBuffer( commandBuffer ) );

	VkFence fence = this->getFence();

	VkSubmitInfo submitInfo = ext::vulkan::initializers::submitInfo();
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commandBuffer;

	auto queue = getQueue( queueType );
	{
		auto lock = this->lockQueue( queue );
		VK_CHECK_RESULT(vkQueueSubmit( queue, 1, &submitInfo, fence));

		if ( immediate ) {
			VkResult res = vkWaitForFences( this->logicalDevice, 1, &fence, VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT );
			VK_CHECK_QUEUE_CHECKPOINT( queue, res );

			this->releaseCheckpoint( commandBuffer );

			this->destroyFence( fence );

			this->reusable.commandBuffers[queueType][limen::thread::current_id()].emplace( commandBuffer );
		} else {
			ext::vulkan::mutex.lock();
			auto& transient = this->transient.commandBuffers[queueType][limen::thread::current_id()];
			transient.commandBuffers.emplace_back(commandBuffer);
			transient.fences.emplace_back(fence);
			ext::vulkan::mutex.unlock();
		}
	}
}
pod::Checkpoint* ext::vulkan::Device::markCommandBuffer( VkCommandBuffer commandBuffer, pod::Checkpoint::Type type, const limen::stl::string& name, const limen::stl::string& info ) {
	if ( !ext::vulkan::settings::validation::checkpoints ) return NULL;

	std::lock_guard<std::mutex> lock( ::checkpointMutex );
	pod::Checkpoint* previous = checkpoints[commandBuffer];
	pod::Checkpoint* pointer = limen::checkpoint::allocate( type, name, info, previous );
	if ( ext::vulkan::vkCmdSetCheckpointNV ) ext::vulkan::vkCmdSetCheckpointNV(commandBuffer, pointer);
	checkpoints[commandBuffer] = pointer;
	return pointer;	
}

ext::vulkan::CommandBuffer ext::vulkan::Device::fetchCommandBuffer( ext::vulkan::QueueEnum queueType, bool immediate ){
	return fetchCommandBuffer( queueType, VK_COMMAND_BUFFER_LEVEL_PRIMARY, immediate );
}
ext::vulkan::CommandBuffer ext::vulkan::Device::fetchCommandBuffer( ext::vulkan::QueueEnum queueType, VkCommandBufferLevel level, bool immediate ){
	return {
		.immediate = immediate,
		.queueType = queueType,
		.handle = this->createCommandBuffer( level, queueType, true, true ),
		.threadId = limen::thread::current_id(),
	};
}
void ext::vulkan::Device::flushCommandBuffer( ext::vulkan::CommandBuffer& commandBuffer ) {
//	return this->flushCommandBuffer( commandBuffer.handle, commandBuffer.queueType, commandBuffer.immediate );
	if ( commandBuffer.handle == VK_NULL_HANDLE ) return;

	LIMEN_CHECKPOINT_MARK( commandBuffer.handle, pod::Checkpoint::END, "end" );
	VK_CHECK_RESULT( vkEndCommandBuffer( commandBuffer.handle ) );

	VkFence fence = this->getFence();

	VkSubmitInfo submitInfo = ext::vulkan::initializers::submitInfo();
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commandBuffer.handle;

	auto queue = getQueue( commandBuffer.queueType, commandBuffer.threadId );
	{
		UploadsSubmit uploads;
		// a copy over what frames read: after the frames submitted before it (taken with their lock, so a frame submitted after it waits on it)
		std::unique_lock<std::mutex> frames;
		if ( commandBuffer.afterFrames ) {
			frames = std::unique_lock<std::mutex>( this->queueLocks->frames );
			this->waitTimeline( submitInfo, uploads, this->framesGraphics.semaphore, this->framesGraphics.submitted.last(), VK_PIPELINE_STAGE_TRANSFER_BIT );
			this->waitTimeline( submitInfo, uploads, this->framesCompute.semaphore, this->framesCompute.submitted.last(), VK_PIPELINE_STAGE_TRANSFER_BIT );
		}
		LIMEN_PROFILE_ZONE( "upload: submitted" );
		auto lock = this->lockQueue( queue );

		if ( !commandBuffer.immediate && commandBuffer.queueType == QueueEnum::TRANSFER ) this->signalUploads( submitInfo, uploads );
		if ( commandBuffer.afterUploads ) this->submitAfterUploads( submitInfo, uploads, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		VK_CHECK_RESULT(vkQueueSubmit( queue, 1, &submitInfo, fence));

		if ( commandBuffer.immediate ) {
			VkResult res = vkWaitForFences( this->logicalDevice, 1, &fence, VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT );
			VK_CHECK_QUEUE_CHECKPOINT( queue, res );

			this->releaseCheckpoint( commandBuffer.handle );

			this->destroyFence( fence );

			this->reusable.commandBuffers[commandBuffer.queueType][commandBuffer.threadId].emplace( commandBuffer.handle );
		} else {
			ext::vulkan::mutex.lock();
			auto& transient = this->transient.commandBuffers[commandBuffer.queueType][commandBuffer.threadId];
			transient.commandBuffers.emplace_back(commandBuffer.handle);
			transient.fences.emplace_back(fence);
			ext::vulkan::mutex.unlock();
		}
	}
}

pod::Checkpoint* ext::vulkan::Device::markCommandBuffer( CommandBuffer& commandBuffer, pod::Checkpoint::Type type, const limen::stl::string& name, const limen::stl::string& info ) {
	if ( !ext::vulkan::settings::validation::checkpoints ) return NULL;

	std::lock_guard<std::mutex> lock( ::checkpointMutex );
	pod::Checkpoint* previous = checkpoints[commandBuffer];
	pod::Checkpoint* pointer = limen::checkpoint::allocate( type, name, info, previous );
	if ( ext::vulkan::vkCmdSetCheckpointNV ) ext::vulkan::vkCmdSetCheckpointNV(commandBuffer, pointer);
	checkpoints[commandBuffer] = pointer;
	return pointer;
}

VkFence ext::vulkan::Device::getFence() {
	VkFence fence;

	if ( !this->reusable.fences.empty() ) {
		fence = this->reusable.fences.top();
		this->reusable.fences.pop();
		return fence;
	}

	VkFenceCreateInfo fenceCreateInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
	VK_CHECK_RESULT(vkCreateFence( this->logicalDevice, &fenceCreateInfo, nullptr, &fence ) );
	VK_REGISTER_HANDLE( fence );
	return fence;
}
void ext::vulkan::Device::retire( VkAccelerationStructureKHR handle, Buffer* buffer ) {
	if ( handle == VK_NULL_HANDLE && ( !buffer || !buffer->buffer ) ) return;
	Retired retired;
	retired.handle = handle;
	if ( buffer && !buffer->aliased ) {
		retired.buffer = *buffer;
		buffer->buffer = VK_NULL_HANDLE;
		buffer->memory = VK_NULL_HANDLE;
		buffer->descriptor = {};
		buffer->stride = {};
		buffer->address = {};
		buffer->mapped = {};
		buffer->allocation = {};
	}
	retired.frames = ext::vulkan::swapchain.buffers + 2;
	ext::vulkan::mutex.lock();
	this->retired.emplace_back( retired );
	ext::vulkan::mutex.unlock();
}
void ext::vulkan::Device::signalUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads ) {
	if ( this->uploads.semaphore == VK_NULL_HANDLE ) return;
	uploads.signalValue = this->uploads.submitted.next();
	uploads.timeline.signalSemaphoreValueCount = 1;
	uploads.timeline.pSignalSemaphoreValues = &uploads.signalValue;
	submitInfo.signalSemaphoreCount = 1;
	submitInfo.pSignalSemaphores = &this->uploads.semaphore;
	submitInfo.pNext = &uploads.timeline;
}
void ext::vulkan::Device::submitAfterUploads( VkSubmitInfo& submitInfo, UploadsSubmit& uploads, VkPipelineStageFlags stage ) {
	this->waitTimeline( submitInfo, uploads, this->uploads.semaphore, this->uploads.submitted.last(), stage );
}
void ext::vulkan::Device::waitTimeline( VkSubmitInfo& submitInfo, UploadsSubmit& uploads, VkSemaphore semaphore, uint64_t value, VkPipelineStageFlags stage ) {
	if ( semaphore == VK_NULL_HANDLE || value == 0 ) return;
	LIMEN_ASSERT( !submitInfo.pNext || submitInfo.pNext == &uploads.timeline );
	// its own waits first, binary ones: their values are not read (a submit info made again: a reused one's timeline signals are not its)
	if ( submitInfo.pWaitSemaphores != uploads.waits ) {
		const uint32_t own = submitInfo.waitSemaphoreCount;
		LIMEN_ASSERT( own < UploadsSubmit::WAITS );
		for ( uint32_t i = 0; i < own; ++i ) {
			uploads.waits[i] = submitInfo.pWaitSemaphores[i];
			uploads.stages[i] = submitInfo.pWaitDstStageMask[i];
			uploads.values[i] = 0;
		}
		submitInfo.pWaitSemaphores = uploads.waits;
		submitInfo.pWaitDstStageMask = uploads.stages;
		if ( submitInfo.pSignalSemaphores != uploads.signals && submitInfo.pSignalSemaphores != &this->uploads.semaphore ) {
			uploads.timeline.signalSemaphoreValueCount = 0;
			uploads.timeline.pSignalSemaphoreValues = nullptr;
		}
	}
	for ( uint32_t i = 0; i < submitInfo.waitSemaphoreCount; ++i ) if ( uploads.waits[i] == semaphore ) { uploads.values[i] = std::max( uploads.values[i], value ); return; }
	const uint32_t at = submitInfo.waitSemaphoreCount;
	LIMEN_ASSERT( at < UploadsSubmit::WAITS );
	uploads.waits[at] = semaphore;
	uploads.stages[at] = stage;
	uploads.values[at] = value;
	submitInfo.waitSemaphoreCount = at + 1;
	uploads.timeline.waitSemaphoreValueCount = at + 1;
	uploads.timeline.pWaitSemaphoreValues = uploads.values;
	submitInfo.pNext = &uploads.timeline;
}
VkResult ext::vulkan::Device::submitFrame( QueueEnum queueType, VkSubmitInfo* submits, UploadsSubmit* const* uploads, uint32_t count, VkFence fence ) {
	if ( !count ) return VK_SUCCESS;
	auto& frames = queueType == QueueEnum::COMPUTE ? this->framesCompute : this->framesGraphics;
	VkQueue queue = this->getQueue( queueType );
	std::lock_guard<std::mutex> guard( this->queueLocks->frames );
	// the uploads since each was queued (the scene's render between) are waited on too
	for ( uint32_t i = 0; i < count; ++i ) this->submitAfterUploads( submits[i], *uploads[i], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT );
	if ( frames.semaphore != VK_NULL_HANDLE ) {
		// the last signals the timeline: its signal waits for every command submitted to the queue before it
		auto& submitInfo = submits[count - 1];
		auto& own = *uploads[count - 1];
		LIMEN_ASSERT( !submitInfo.pNext || submitInfo.pNext == &own.timeline );
		if ( !submitInfo.pNext ) { own.timeline.waitSemaphoreValueCount = 0; own.timeline.pWaitSemaphoreValues = nullptr; } // (no timeline waited on: a reused one's are not its)
		const uint32_t signals = submitInfo.signalSemaphoreCount;
		LIMEN_ASSERT( signals < UploadsSubmit::WAITS );
		for ( uint32_t i = 0; i < signals; ++i ) {
			own.signals[i] = submitInfo.pSignalSemaphores[i];
			own.signalValues[i] = 0;
		}
		own.signals[signals] = frames.semaphore;
		own.signalValues[signals] = frames.submitted.next();
		submitInfo.signalSemaphoreCount = signals + 1;
		submitInfo.pSignalSemaphores = own.signals;
		own.timeline.signalSemaphoreValueCount = signals + 1;
		own.timeline.pSignalSemaphoreValues = own.signalValues;
		submitInfo.pNext = &own.timeline;
	}
	auto lock = this->lockQueue( queue );
	LIMEN_PROFILE_ZONE( "frame: submitted" );
	const VkResult result = vkQueueSubmit( queue, count, submits, fence );
	VK_CHECK_QUEUE_CHECKPOINT( queue, result );
	return result;
}
void ext::vulkan::Device::destroyFence( VkFence fence ) {
//	vkDestroyFence( this->logicalDevice, fence, nullptr );
	VK_CHECK_RESULT(vkResetFences( this->logicalDevice, 1, &fence ) );
	this->reusable.fences.emplace( fence );
}

ext::vulkan::Buffer ext::vulkan::Device::createBuffer(
	const void* data,
	VkDeviceSize size,
	VkBufferUsageFlags usage,
	VkMemoryPropertyFlags memoryProperties
) {
	ext::vulkan::Buffer buffer;
	VK_CHECK_RESULT(createBuffer(data, size, usage, memoryProperties, buffer));
	return buffer;
}
VkResult ext::vulkan::Device::createBuffer(
	const void* data,
	VkDeviceSize size,
	VkBufferUsageFlags usage,
	VkMemoryPropertyFlags memoryProperties,
	ext::vulkan::Buffer& buffer
) {
	buffer.device = this;
	buffer.usage = usage;
	buffer.memoryProperties = memoryProperties;

	// Create the buffer handle
	VkBufferCreateInfo bufferCreateInfo = ext::vulkan::initializers::bufferCreateInfo(usage, size);
	if ( const VkResult result = buffer.allocate( bufferCreateInfo ); result != VK_SUCCESS ) return result;

	if ( data != nullptr ) {
		void* map = buffer.map();
		if ( !map ) return VK_ERROR_MEMORY_MAP_FAILED;
		limen::stl::memcpy(map, data, size);
		buffer.unmap();
	}

	// Initialize a default descriptor that covers the whole buffer size
	buffer.updateDescriptor();

	// Attach the memory to the buffer object
	return VK_SUCCESS;
}
ext::vulkan::Buffer ext::vulkan::Device::fetchTransientBuffer(
	const void* data,
	VkDeviceSize size,
	VkBufferUsageFlags usage,
	VkMemoryPropertyFlags memoryProperties
) {

	// (its alias taken under the lock: another thread's emplace moves what the reference is to)
	std::lock_guard<std::mutex> lock( ext::vulkan::mutex );
	auto& buffer = this->transient.buffers.emplace_back();
	if ( this->createBuffer(data, size, usage, memoryProperties, buffer) != VK_SUCCESS ) {
		buffer.destroy( false );
		this->transient.buffers.pop_back();
		return {}; // (no buffer: its caller copies nothing)
	}
	return buffer.alias();
}
VkCommandPool ext::vulkan::Device::getCommandPool( ext::vulkan::QueueEnum queueEnum) {
	return this->getCommandPool( queueEnum, limen::thread::current_id() );
}
VkQueue ext::vulkan::Device::getQueue( ext::vulkan::QueueEnum queueEnum ) {
	return this->getQueue( queueEnum, limen::thread::current_id() );
}
VkCommandPool ext::vulkan::Device::getCommandPool( ext::vulkan::QueueEnum queueEnum, limen::thread::id_t id ) {
	auto& device = *this;
	
	uint32_t index{0};
	limen::ThreadUnique<VkCommandPool>* commandPool{NULL};

	switch ( queueEnum ) {
		case QueueEnum::GRAPHICS:
			index = device.queueFamilyIndices.graphics;
			commandPool = &this->commandPool.graphics;
		break;
		case QueueEnum::COMPUTE:
			index = device.queueFamilyIndices.compute;
			commandPool = &this->commandPool.compute;
		break;
		case QueueEnum::TRANSFER:
			index = device.queueFamilyIndices.transfer;
			commandPool = &this->commandPool.transfer;
		break;
	}
	LIMEN_ASSERT( commandPool );
	auto guard = commandPool->guardMutex(id);
	bool exists = commandPool->has(id);
	VkCommandPool& pool = commandPool->get(id);
	if ( !exists ) {
		VkCommandPoolCreateFlags createFlags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		VkCommandPoolCreateInfo cmdPoolInfo = {};
		cmdPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
		cmdPoolInfo.queueFamilyIndex = index;
		cmdPoolInfo.flags = createFlags;
		if ( vkCreateCommandPool( this->logicalDevice, &cmdPoolInfo, nullptr, &pool ) != VK_SUCCESS )
			LIMEN_EXCEPTION("Vulkan error: failed to create command pool for graphics!");
		VK_REGISTER_HANDLE( pool );
	}
	return pool;
}
VkQueue ext::vulkan::Device::getQueue( ext::vulkan::QueueEnum queueEnum, limen::thread::id_t id ) {
	auto& device = *this;

	uint32_t familyIndex = 0;
	uint32_t index = 0;
	limen::ThreadUnique<VkQueue>* commandPool{NULL};
	switch ( queueEnum ) {
		case QueueEnum::GRAPHICS:
			familyIndex = device.queueFamilyIndices.graphics;
			commandPool = &queues.graphics;
			index = device.queueIndices.graphics;
		break;
		case QueueEnum::PRESENT:
			familyIndex = device.queueFamilyIndices.present;
			commandPool = &queues.present;
			index = device.queueIndices.present;
		break;
		case QueueEnum::COMPUTE:
			familyIndex = device.queueFamilyIndices.compute;
			commandPool = &queues.compute;
			index = device.queueIndices.compute;
		break;
		case QueueEnum::TRANSFER:
			familyIndex = device.queueFamilyIndices.transfer;
			commandPool = &queues.transfer;
			index = device.queueIndices.transfer;
		break;
	case QueueEnum::ACQUIRE:
			familyIndex = device.queueFamilyIndices.acquire;
			commandPool = &queues.acquire;
			index = device.queueIndices.acquire;
		break;
	}
	LIMEN_ASSERT( commandPool );
	auto guard = commandPool->guardMutex(id);
	bool exists = commandPool->has(id);
	VkQueue& queue = commandPool->get(id);
	if ( !exists ) {
		vkGetDeviceQueue( device, familyIndex, index, &queue );
	}
	return queue;
}
std::unique_lock<std::mutex> ext::vulkan::Device::lockQueue( VkQueue queue ) {
	LIMEN_ASSERT( this->queueLocks );
	std::lock_guard<std::mutex> guard( this->queueLocks->mutex );
	auto& locks = this->queueLocks->locks;
	auto it = locks.find( queue );
	if ( it == locks.end() ) it = locks.emplace( queue, std::make_unique<std::mutex>() ).first;
	return std::unique_lock<std::mutex>( *it->second );
}
std::unique_lock<std::mutex> ext::vulkan::Device::lockPool( VkCommandPool pool ) {
	LIMEN_ASSERT( this->queueLocks );
	std::lock_guard<std::mutex> guard( this->queueLocks->mutex );
	auto& locks = this->queueLocks->poolLocks;
	auto it = locks.find( pool );
	if ( it == locks.end() ) it = locks.emplace( pool, std::make_unique<std::mutex>() ).first;
	return std::unique_lock<std::mutex>( *it->second );
}

namespace {
	limen::stl::vector<limen::stl::string> requestInstanceLayers() {
		limen::stl::vector<limen::stl::string> instanceLayers = {
		//	"VK_LAYER_KHRONOS_synchronization2",
		};
		// Assert validation layers
		if ( ext::vulkan::settings::validation::enabled ) instanceLayers.emplace_back("VK_LAYER_KHRONOS_validation");
		
		{
			uint32_t layerCount;
			vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
			limen::stl::vector<VkLayerProperties> availableLayers(layerCount);
			vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

			// a layer asked for that is not installed (the validation layer without the SDK): left out
			std::erase_if( instanceLayers, [&]( const limen::stl::string& layerName ) {
				const bool layerFound = std::any_of( availableLayers.begin(), availableLayers.end(), [&]( const VkLayerProperties& layerProperties ) { return layerName == layerProperties.layerName; } );
				if ( layerFound ) { VK_VALIDATION_MESSAGE("Vulkan layer enabled: {}", layerName); }
				else LIMEN_MSG_WARNING("Vulkan: the layer {} was asked for, but is not installed: left out", layerName);
				return !layerFound;
			} );
		}
		return instanceLayers;
	}
}

namespace {
	// feature structs are chained through pNext, they live until vkCreateDevice has read them
	struct DeviceFeatureStructs {
		VkPhysicalDeviceFeatures2 physicalDeviceFeatures2{};
		VkPhysicalDeviceVulkan11Features physicalDeviceVulkan11Features{};
		VkPhysicalDeviceVulkan12Features physicalDeviceVulkan12Features{};
		VkPhysicalDeviceDescriptorIndexingFeatures descriptorIndexingFeatures{};
		VkPhysicalDeviceBufferDeviceAddressFeatures bufferDeviceAddressFeatures{};
		VkPhysicalDeviceShaderDrawParametersFeatures shaderDrawParametersFeatures{};
		VkPhysicalDeviceRobustness2FeaturesEXT robustnessFeatures{};
		VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures{};
		VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures{};
		VkPhysicalDeviceShaderClockFeaturesKHR shaderClockFeatures{};
		VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR fragmentShaderBarycentricFeatures{};
		VkPhysicalDeviceSubgroupSizeControlFeatures subgroupSizeControlFeatures{};
	};

	void chainDeviceFeatures( ext::vulkan::Device& device, DeviceFeatureStructs& features, VkDeviceCreateInfo& deviceCreateInfo, VkDeviceGroupDeviceCreateInfo& groupDeviceCreateInfo ) {
		auto& extensions = device.extensions;
		auto& enabledFeatures = device.enabledFeatures;
		auto& physicalDeviceFeatures2 = features.physicalDeviceFeatures2;
		auto& physicalDeviceVulkan11Features = features.physicalDeviceVulkan11Features;
		auto& physicalDeviceVulkan12Features = features.physicalDeviceVulkan12Features;
		auto& descriptorIndexingFeatures = features.descriptorIndexingFeatures;
		auto& bufferDeviceAddressFeatures = features.bufferDeviceAddressFeatures;
		auto& shaderDrawParametersFeatures = features.shaderDrawParametersFeatures;
		auto& robustnessFeatures = features.robustnessFeatures;
		auto& rayQueryFeatures = features.rayQueryFeatures;
		auto& accelerationStructureFeatures = features.accelerationStructureFeatures;
		auto& shaderClockFeatures = features.shaderClockFeatures;
		auto& fragmentShaderBarycentricFeatures = features.fragmentShaderBarycentricFeatures;
		auto& subgroupSizeControlFeatures = features.subgroupSizeControlFeatures;

		struct BaseStructure {
			VkStructureType	sType;
			void*			  pNext;
		};
		std::queue<void*> chain = {};


		VkPhysicalDeviceFeatures2 enabledDeviceFeatures2{};
		VkPhysicalDeviceVulkan11Features enabledPhysicalDeviceVulkan11Features{};
		VkPhysicalDeviceVulkan12Features enabledPhysicalDeviceVulkan12Features{};
		{
			enabledDeviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
			enabledPhysicalDeviceVulkan11Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
			enabledPhysicalDeviceVulkan12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

			enabledPhysicalDeviceVulkan11Features.pNext = &enabledPhysicalDeviceVulkan12Features;
			enabledDeviceFeatures2.pNext = &enabledPhysicalDeviceVulkan11Features;

			vkGetPhysicalDeviceFeatures2(device.physicalDevice, &enabledDeviceFeatures2);
		}

		if ( ext::vulkan::settings::requested::featureChain["physicalDevice2"].as<bool>(false) ) {
			physicalDeviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
			physicalDeviceFeatures2.features = enabledFeatures;
			chain.push( &physicalDeviceFeatures2 );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "physicalDeviceFeatures2" );
		}
		if ( ext::vulkan::settings::requested::featureChain["physicalDeviceVulkan11"].as<bool>(false) ) {
			physicalDeviceVulkan11Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
			enableRequestedDeviceFeatures11( enabledPhysicalDeviceVulkan11Features, physicalDeviceVulkan11Features );
			chain.push( &physicalDeviceVulkan11Features );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "physicalDeviceVulkan11Features" );
		} else {
			// Only add the standalone extension struct if we ARE NOT using the Vulkan 1.1 core struct!
			if ( ext::vulkan::settings::requested::featureChain["shaderDrawParameters"].as<bool>(false) ) {
				shaderDrawParametersFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES;
				shaderDrawParametersFeatures.shaderDrawParameters = VK_TRUE;
				chain.push( &shaderDrawParametersFeatures );
				VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "shaderDrawParametersFeatures" );
			}
		}
		if ( ext::vulkan::settings::requested::featureChain["physicalDeviceVulkan12"].as<bool>(false) ) {
			physicalDeviceVulkan12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
			enableRequestedDeviceFeatures12( enabledPhysicalDeviceVulkan12Features, physicalDeviceVulkan12Features );
			chain.push( &physicalDeviceVulkan12Features );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "physicalDeviceVulkan12Features" );
		} else {
			if ( ext::vulkan::settings::requested::featureChain["descriptorIndexing"].as<bool>(false) && extensions.enabled.device[VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME] ) {
				// core for Vulkan 1.3+
				descriptorIndexingFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT;
				descriptorIndexingFeatures.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
				descriptorIndexingFeatures.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
				descriptorIndexingFeatures.runtimeDescriptorArray = VK_TRUE;
				descriptorIndexingFeatures.descriptorBindingVariableDescriptorCount = VK_TRUE;
				chain.push( &descriptorIndexingFeatures );
				VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "descriptorIndexingFeatures" );
			}
			// core for Vulkan 1.3+
			if ( ext::vulkan::settings::requested::featureChain["bufferDeviceAddress"].as<bool>(false) && extensions.enabled.device[VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME] ) {
				bufferDeviceAddressFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
				bufferDeviceAddressFeatures.bufferDeviceAddress = VK_TRUE;
				chain.push( &bufferDeviceAddressFeatures );
				VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "bufferDeviceAddressFeatures" );
			}
		}

		// feature structs may only be enabled if their device extension is enabled, or the driver
		// rejects device creation with FEATURE_NOT_PRESENT -- on 1.3 instances ray_query/barycentric
		// are core features and the extensions aren't even enumerated by the driver
		if ( ext::vulkan::settings::requested::featureChain["robustness"].as<bool>(false) && extensions.enabled.device[VK_EXT_ROBUSTNESS_2_EXTENSION_NAME] ) {
			robustnessFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
			robustnessFeatures.nullDescriptor = VK_TRUE;
			chain.push( &robustnessFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "robustnessFeatures" );
		}

		if ( ext::vulkan::settings::requested::featureChain["shaderClock"].as<bool>(false) && extensions.enabled.device[VK_KHR_SHADER_CLOCK_EXTENSION_NAME] ) {
			shaderClockFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR;
			shaderClockFeatures.shaderSubgroupClock = VK_TRUE;
			shaderClockFeatures.shaderDeviceClock = VK_TRUE;
			chain.push( &shaderClockFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "shaderClockFeatures" );
		}
		if ( ext::vulkan::settings::requested::featureChain["fragmentShaderBarycentric"].as<bool>(false) && extensions.enabled.device[VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME] ) {
			fragmentShaderBarycentricFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR;
			fragmentShaderBarycentricFeatures.fragmentShaderBarycentric = VK_TRUE;
			chain.push( &fragmentShaderBarycentricFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "fragmentShaderBarycentricFeatures" );
		}
		if ( ext::vulkan::settings::requested::featureChain["rayQuery"].as<bool>(false) && extensions.enabled.device[VK_KHR_RAY_QUERY_EXTENSION_NAME] ) {
			rayQueryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
			rayQueryFeatures.rayQuery = VK_TRUE;
			chain.push( &rayQueryFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "rayQueryFeatures" );
		}
		if ( ext::vulkan::settings::requested::featureChain["accelerationStructure"].as<bool>(false) && extensions.enabled.device[VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME] ) {
			accelerationStructureFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
			accelerationStructureFeatures.accelerationStructure = VK_TRUE;
		//	accelerationStructureFeatures.accelerationStructureHostCommands = VK_TRUE;
			accelerationStructureFeatures.descriptorBindingAccelerationStructureUpdateAfterBind = VK_TRUE;
			chain.push( &accelerationStructureFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "accelerationStructureFeatures" );
		}
		if ( ext::vulkan::settings::requested::featureChain["subgroupSizeControl"].as<bool>(false) ) {
			subgroupSizeControlFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES;
			subgroupSizeControlFeatures.subgroupSizeControl = VK_TRUE;
			chain.push( &subgroupSizeControlFeatures );
			VK_VALIDATION_MESSAGE("Enabled feature chain: {}", "subgroupSizeControlFeatures" );
		}

		BaseStructure* next = (BaseStructure*) &deviceCreateInfo;
		while ( !chain.empty() ) {
			BaseStructure* front = (BaseStructure*) chain.front();
			next->pNext = front;
			next = front;
			chain.pop();
		}

		if ( ext::vulkan::settings::experimental::enableMultiGPU ) {
			LIMEN_MSG_DEBUG_IN(Render, "Multiple devices supported, using {} devices...", groupDeviceCreateInfo.physicalDeviceCount);
			accelerationStructureFeatures.pNext = &groupDeviceCreateInfo;
		}
	}
}

// initialize(), a stage at a time
void ext::vulkan::Device::enumerateInstanceExtensions() {
	[[maybe_unused]] auto& device = *this;
	// Get extensions
	limen::stl::vector<limen::stl::string> requestedExtensions = ext::vulkan::surfaceExtensions( window->native(), ext::vulkan::settings::validation::enabled );
	// Load any requested extensions
	requestedExtensions.insert( requestedExtensions.end(), ext::vulkan::settings::requested::instanceExtensions.begin(), ext::vulkan::settings::requested::instanceExtensions.end() );

#if LIMEN_USE_OPENVR
	// OpenVR Support
	if ( ext::openvr::enabled ) VRInstanceExtensions(requestedExtensions);
#endif
	{
		if ( ext::vulkan::settings::validation::enabled )
			for ( auto ext : requestedExtensions )
				LIMEN_MSG_INFO("Requested instance extension: {}", ext);

		uint32_t extensionsCount = 0;
		uint32_t enabledExtensionsCount = 0;
		
		VK_CHECK_RESULT(vkEnumerateInstanceExtensionProperties( NULL, &extensionsCount, NULL ));
		extensions.properties.instance.resize(extensionsCount);
		VK_CHECK_RESULT( vkEnumerateInstanceExtensionProperties( NULL, &extensionsCount, extensions.properties.instance.data() ) );

		validateRequestedExtensions( extensions.properties.instance, requestedExtensions, extensions.supported.instance );
	}
	//
	// headless mode can't create a headless surface; render offscreen with no VkSurfaceKHR and no swapchain
	if ( limen::headless && std::find( extensions.supported.instance.begin(), extensions.supported.instance.end(), limen::stl::string( VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME ) ) == extensions.supported.instance.end() ) {
		this->surfaceless = true;
		LIMEN_MSG_ERROR("Driver does not expose VK_EXT_headless_surface; continuing surfaceless");
		// un-request the surface extensions so the instance can be created without them
		requestedExtensions.erase( std::remove( requestedExtensions.begin(), requestedExtensions.end(), limen::stl::string( VK_KHR_SURFACE_EXTENSION_NAME ) ), requestedExtensions.end() );
		requestedExtensions.erase( std::remove( requestedExtensions.begin(), requestedExtensions.end(), limen::stl::string( VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME ) ), requestedExtensions.end() );
		extensions.supported.instance.erase( std::remove( extensions.supported.instance.begin(), extensions.supported.instance.end(), limen::stl::string( VK_KHR_SURFACE_EXTENSION_NAME ) ), extensions.supported.instance.end() );
		extensions.supported.instance.erase( std::remove( extensions.supported.instance.begin(), extensions.supported.instance.end(), limen::stl::string( VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME ) ), extensions.supported.instance.end() );
	}
}

void ext::vulkan::Device::createInstance( const limen::stl::vector<limen::stl::string>& instanceLayers ) {
	[[maybe_unused]] auto& device = *this;
	limen::stl::vector<limen::stl::string> instanceExtensions;
	for ( auto& s : extensions.supported.instance ) {
		VK_VALIDATION_MESSAGE("Enabled instance extension: {}", s);
		instanceExtensions.emplace_back( s );
		extensions.enabled.instance[s] = true;
	}

	auto cInstanceExtensions = limen::string::cStrings( instanceExtensions );
	auto cInstanceLayers = limen::string::cStrings( instanceLayers );

	VkApplicationInfo appInfo = {};
	appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	appInfo.pApplicationName = "Program";
	appInfo.pEngineName = "Engine";
	appInfo.applicationVersion = VK_MAKE_VERSION(1, 3, 0);
	appInfo.engineVersion = VK_MAKE_VERSION(1, 3, 0);
	appInfo.apiVersion = VK_API_VERSION_1_3;

	if ( ext::vulkan::settings::version <= 1.0 ) {
		appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
		appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
		appInfo.apiVersion = VK_API_VERSION_1_0;
	} else if ( ext::vulkan::settings::version <= 1.1 ) {
		appInfo.applicationVersion = VK_MAKE_VERSION(1, 1, 0);
		appInfo.engineVersion = VK_MAKE_VERSION(1, 1, 0);
		appInfo.apiVersion = VK_API_VERSION_1_1;
	} else if ( ext::vulkan::settings::version <= 1.2 ) {
		appInfo.applicationVersion = VK_MAKE_VERSION(1, 2, 0);
		appInfo.engineVersion = VK_MAKE_VERSION(1, 2, 0);
		appInfo.apiVersion = VK_API_VERSION_1_2;
	} else if ( ext::vulkan::settings::version <= 1.3 ) {
		appInfo.applicationVersion = VK_MAKE_VERSION(1, 3, 0);
		appInfo.engineVersion = VK_MAKE_VERSION(1, 3, 0);
		appInfo.apiVersion = VK_API_VERSION_1_3;
	}

	VkInstanceCreateInfo createInfo = {};
	createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	createInfo.pApplicationInfo = &appInfo;

	createInfo.enabledExtensionCount = static_cast<uint32_t>(cInstanceExtensions.size());
	createInfo.ppEnabledExtensionNames = cInstanceExtensions.data();

	createInfo.enabledLayerCount = static_cast<uint32_t>(cInstanceLayers.size());
	createInfo.ppEnabledLayerNames = cInstanceLayers.data();

	VK_CHECK_RESULT( vkCreateInstance( &createInfo, nullptr, &this->instance ));
	VK_REGISTER_HANDLE( this->instance );

	{
		ext::vulkan::Enabled payload;
		for ( auto& s : instanceExtensions ) payload.names.emplace_back( s );
		limen::hook::call("vulkan:Instance.ExtensionsEnabled", payload);
	}
}

void ext::vulkan::Device::setupDebugMessenger() {
	[[maybe_unused]] auto& device = *this;
	if ( ext::vulkan::settings::validation::enabled ) {
		VkDebugUtilsMessengerCreateInfoEXT createInfo = {};

		createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
		createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
		createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
		createInfo.pfnUserCallback = ext::vulkan::debugCallback;
		createInfo.pUserData = nullptr; // Optional

		VK_CHECK_RESULT(CreateDebugUtilsMessengerEXT( this->instance, &createInfo, nullptr, &this->debugMessenger ));
	}
}

void ext::vulkan::Device::pickPhysicalDevice( limen::stl::vector<VkPhysicalDevice>& physicalDevices ) {
	[[maybe_unused]] auto& device = *this;
	
	uint32_t deviceCount = 0;
	limen::stl::vector<::DeviceInfo> deviceInfos; // defined outside if we want to "multi"-gpu
	{
		vkEnumeratePhysicalDevices( this->instance, &deviceCount, nullptr );
		if ( deviceCount == 0 ) LIMEN_EXCEPTION("Vulkan error: failed to find GPUs with Vulkan support!");


		deviceInfos.reserve(deviceCount);
		physicalDevices.resize(deviceCount);

		vkEnumeratePhysicalDevices( this->instance, &deviceCount, physicalDevices.data() );
		
		size_t bestDeviceIndex = 0;
		for ( size_t i = 0; i < deviceCount; ++i ) {
			auto& deviceInfo = deviceInfos.emplace_back( rate(*this, physicalDevices[i]) );
			VK_VALIDATION_MESSAGE("[{}] Found device: {} (score: {} | device ID: {} | vendor ID: {} | API version: {} | driver version: {})", i, deviceInfo.properties.deviceName, deviceInfo.score, deviceInfo.properties.deviceID, deviceInfo.properties.vendorID, deviceInfo.properties.apiVersion, deviceInfo.properties.driverVersion );
		/*
			VK_VALIDATION_MESSAGE("[" << i << "] "
				"Found device: " << deviceInfo.properties.deviceName << " ("
				"score: " << deviceInfo.score << " | "
				"device ID: " << deviceInfo.properties.deviceID << " | "
				"vendor ID: " << deviceInfo.properties.vendorID << " | "
				"API version: " << deviceInfo.properties.apiVersion << " | "
				"driver version: " << deviceInfo.properties.driverVersion << ")"
			);
		*/
			if ( ext::vulkan::settings::gpuID == deviceInfo.properties.deviceID ) {
				bestDeviceIndex = i;
				break;
			}
			
			if ( settings::experimental::enableMultiGPU && deviceInfos[bestDeviceIndex].properties.vendorID != deviceInfo.properties.vendorID ) settings::experimental::enableMultiGPU = false;
			if ( deviceInfos[bestDeviceIndex].score >= deviceInfo.score ) continue;
			bestDeviceIndex = i;
		}
		if ( 0 <= ext::vulkan::settings::gpuID && ext::vulkan::settings::gpuID < deviceCount ) {
			bestDeviceIndex = ext::vulkan::settings::gpuID;
		}
		auto& deviceInfo = deviceInfos[bestDeviceIndex];
		this->physicalDevice = deviceInfo.handle;
		VK_VALIDATION_MESSAGE("Using device #{}: (score: {} | device ID: {} | vendor ID: {} | API version: {} | driver version: {})", bestDeviceIndex, deviceInfo.properties.deviceName, deviceInfo.score, deviceInfo.properties.deviceID, deviceInfo.properties.vendorID, deviceInfo.properties.apiVersion, deviceInfo.properties.driverVersion );
	/*
		VK_VALIDATION_MESSAGE("Using device #" << bestDeviceIndex << " ("
			"score: " << deviceInfo.score << " | "
			"device ID: " << deviceInfo.properties.deviceID << " | "
			"vendor ID: " << deviceInfo.properties.vendorID << " | "
			"API version: " << deviceInfo.properties.apiVersion << " | "
			"driver version: " << deviceInfo.properties.driverVersion << ")"
		);
	*/
	}
}

void ext::vulkan::Device::queryPhysicalDevice() {
	[[maybe_unused]] auto& device = *this;
	{
		vkGetPhysicalDeviceProperties( this->physicalDevice, &properties );
		// Features should be checked by the examples before using them
		vkGetPhysicalDeviceFeatures( this->physicalDevice, &features );
		// Memory properties are used regularly for creating all kinds of buffers
		vkGetPhysicalDeviceMemoryProperties( this->physicalDevice, &memoryProperties );
	}
	{
		properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
		memoryProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;

		vkGetPhysicalDeviceProperties2( this->physicalDevice, &properties2 );
		// Features should be checked by the examples before using them
		vkGetPhysicalDeviceFeatures2( this->physicalDevice, &features2 );
		// Memory properties are used regularly for creating all kinds of buffers
		vkGetPhysicalDeviceMemoryProperties2( this->physicalDevice, &memoryProperties2 );
	}
	{
		// texture arrays are runtime arrays of `engine.scenes.textures.max`, clamped to the device, partially bound
		VkPhysicalDeviceVulkan12Properties vulkan12 = {}; vulkan12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
		VkPhysicalDeviceProperties2 asked = {}; asked.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2; asked.pNext = &vulkan12;
		vkGetPhysicalDeviceProperties2( this->physicalDevice, &asked );
		const auto& limits = properties.limits;
		uint32_t limit = std::min( { limits.maxPerStageDescriptorSampledImages, limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSampledImages, limits.maxDescriptorSetSamplers } );
		if ( vulkan12.maxPerStageDescriptorUpdateAfterBindSampledImages > 0 ) limit = std::min( { vulkan12.maxPerStageDescriptorUpdateAfterBindSampledImages, vulkan12.maxPerStageDescriptorUpdateAfterBindSamplers, vulkan12.maxDescriptorSetUpdateAfterBindSampledImages, vulkan12.maxDescriptorSetUpdateAfterBindSamplers } );
		descriptorArrayLimit = limit;
		const auto& max = limen::scene::settings.max;
		struct { const char* key; const uint32_t& wanted; uint32_t share; } kinds[] = { { "2D", max.textures2D, 2 }, { "cube", max.texturesCube, 8 }, { "3D", max.textures3D, 8 } };
		for ( auto& kind : kinds ) {
			const uint32_t wanted = kind.wanted, allowed = std::max<uint32_t>( 1, limit / kind.share );
			if ( wanted <= allowed ) continue;
			LIMEN_MSG_WARNING( "Vulkan: engine.scenes.textures.max.{} is {} and the device holds {} in an array: using that", kind.key, wanted, allowed );
			ext::json::Value value; value = allowed;
			limen::settings::set( FMT_FORMAT( "engine.scenes.textures.max.{}", kind.key ), value, false ); // (this run's)
		}
		LIMEN_MSG_DEBUG_IN( Render, "Descriptor arrays: the device holds {} sampled images a stage; the shaders' arrays are {} 2D, {} cube and {} 3D", limit, max.textures2D, max.texturesCube, max.textures3D );
	}
	// Queue family properties, used for setting up requested queues upon device creation
	uint32_t queueFamilyCount;
	vkGetPhysicalDeviceQueueFamilyProperties( this->physicalDevice, &queueFamilyCount, nullptr );
	// assert(queueFamilyCount > 0);
	queueFamilyProperties.resize(queueFamilyCount);
	vkGetPhysicalDeviceQueueFamilyProperties( this->physicalDevice, &queueFamilyCount, queueFamilyProperties.data() );
	{
		VkSampleCountFlags counts = properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts;
		uint8_t maxSamples = 1;
		if (counts & VK_SAMPLE_COUNT_64_BIT) maxSamples = 64;
		else if (counts & VK_SAMPLE_COUNT_32_BIT) maxSamples = 32;
		else if (counts & VK_SAMPLE_COUNT_16_BIT) maxSamples = 16;
		else if (counts & VK_SAMPLE_COUNT_8_BIT) maxSamples = 8;
		else if (counts & VK_SAMPLE_COUNT_4_BIT) maxSamples = 4;
		else if (counts & VK_SAMPLE_COUNT_2_BIT) maxSamples = 2;
		ext::vulkan::settings::msaa = std::min( maxSamples, ext::vulkan::settings::msaa );
	}
}

void ext::vulkan::Device::planQueues( VkQueueFlags requestedQueueTypes, limen::stl::vector<VkDeviceQueueCreateInfo>& queueCreateInfos, limen::stl::vector<limen::stl::vector<float>>& queuePriorities ) {
	[[maybe_unused]] auto& device = *this;
	// Desired queues need to be requested upon logical device creation
	// Due to differing queue family configurations of Vulkan implementations this can be a bit tricky, especially if the application
	// requests different queue types
	// Get queue family indices for the requested queue family types
	// Note that the indices may overlap depending on the implementation

	// Graphics queue
	if ( requestedQueueTypes & VK_QUEUE_GRAPHICS_BIT ) {
		queueFamilyIndices.graphics = getQueueFamilyIndex(VK_QUEUE_GRAPHICS_BIT);
	} else {
		queueFamilyIndices.graphics = 0; // VK_NULL_HANDLE;
	}
	// Dedicated compute queue
	if ( requestedQueueTypes & VK_QUEUE_COMPUTE_BIT ) {
		queueFamilyIndices.compute = getQueueFamilyIndex(VK_QUEUE_COMPUTE_BIT);
	} else {
		// Else we use the same queue
		queueFamilyIndices.compute = queueFamilyIndices.graphics;
	}
	// Dedicated transfer queue
	if ( requestedQueueTypes & VK_QUEUE_TRANSFER_BIT ) {
		queueFamilyIndices.transfer = getQueueFamilyIndex(VK_QUEUE_TRANSFER_BIT);
	} else {
		// Else we use the same queue
		queueFamilyIndices.transfer = queueFamilyIndices.graphics;
	}
	// Present queue (must be resolved before tallying, queues are created per-family)
	{
		uint32_t graphicsQueueNodeIndex = UINT32_MAX;
		uint32_t presentQueueNodeIndex = UINT32_MAX;
		uint32_t computeQueueNodeIndex = UINT32_MAX;
		uint32_t transferQueueNodeIndex = UINT32_MAX;

		int i = 0;
		for (const auto& queueFamily : queueFamilyProperties) {
			if ( queueFamily.queueCount > 0 && queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT ) {
				graphicsQueueNodeIndex = i;
			}

			if ( queueFamily.queueCount > 0 && queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT ) {
				computeQueueNodeIndex = i;
			}

			if ( queueFamily.queueCount > 0 && queueFamily.queueFlags & VK_QUEUE_TRANSFER_BIT ) {
				transferQueueNodeIndex = i;
			}

			VkBool32 presentSupport = false;
			if ( !surfaceless ) vkGetPhysicalDeviceSurfaceSupportKHR( this->physicalDevice, i, surface, &presentSupport );
			if ( queueFamily.queueCount > 0 && presentSupport ) {
				presentQueueNodeIndex = i;
			}

			if ( graphicsQueueNodeIndex != UINT32_MAX && presentQueueNodeIndex != UINT32_MAX && computeQueueNodeIndex != UINT32_MAX ) break;

			i++;
		}

		if ( presentQueueNodeIndex == UINT32_MAX ) presentQueueNodeIndex = queueFamilyIndices.graphics;
		queueFamilyIndices.present = presentQueueNodeIndex;
	}
	// Dedicated acquire queue
	{
		queueFamilyIndices.acquire = queueFamilyIndices.present;
	}

	// tally up how many queues we need
	std::map<uint32_t, uint32_t> requestedQueuesPerFamily;
	requestedQueuesPerFamily[queueFamilyIndices.graphics]++;
	requestedQueuesPerFamily[queueFamilyIndices.compute]++;
	requestedQueuesPerFamily[queueFamilyIndices.transfer]++;
	requestedQueuesPerFamily[queueFamilyIndices.present]++;
	requestedQueuesPerFamily[queueFamilyIndices.acquire]++;

	for ( const auto& [ familyIndex, requestedCount ] : requestedQueuesPerFamily ) {
		uint32_t maxSupported = queueFamilyProperties[familyIndex].queueCount;
		uint32_t actualCount = std::min( requestedCount, maxSupported );

		queuePriorities.emplace_back(limen::stl::vector<float>(actualCount, 1.0f));

		VkDeviceQueueCreateInfo queueInfo{};
		queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueInfo.queueFamilyIndex = familyIndex;
		queueInfo.queueCount = actualCount;
		queueInfo.pQueuePriorities = queuePriorities.back().data();

		queueCreateInfos.emplace_back(queueInfo);
	}

	{
		std::map<uint32_t, uint32_t> familyIndexCounters;
		auto assignQueueIndex = [&](uint32_t family) -> uint32_t {
			// roles may share a queue when the family has fewer queues than requested
			uint32_t available = MAX( 1, std::min( requestedQueuesPerFamily[family], queueFamilyProperties[family].queueCount ) );
			auto& counter = familyIndexCounters[family];
			uint32_t index = counter % available;
			counter++;
			return index;
		};

		device.queueIndices.graphics = assignQueueIndex( device.queueFamilyIndices.graphics );
		device.queueIndices.compute  = assignQueueIndex( device.queueFamilyIndices.compute );
		device.queueIndices.transfer = assignQueueIndex( device.queueFamilyIndices.transfer );
		device.queueIndices.present  = assignQueueIndex( device.queueFamilyIndices.present );
		device.queueIndices.acquire  = assignQueueIndex( device.queueFamilyIndices.acquire );
	}
}

void ext::vulkan::Device::createLogicalDevice( const limen::stl::vector<VkPhysicalDevice>& physicalDevices ) {
	[[maybe_unused]] auto& device = *this;
	bool useSwapChain = true;
	VkQueueFlags requestedQueueTypes = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
	limen::stl::vector<limen::stl::string> requestedExtensions;
	requestedExtensions.insert( requestedExtensions.end(), ext::vulkan::settings::requested::deviceExtensions.begin(), ext::vulkan::settings::requested::deviceExtensions.end() );
#if LIMEN_USE_OPENVR		
	// OpenVR Support
	if ( ext::openvr::enabled ) {
		VRDeviceExtensions( this->physicalDevice, requestedExtensions);
	}
#endif
	{
		// Allocate enough ExtensionProperties to support all extensions being enabled
		for ( auto ext : requestedExtensions ) VK_VALIDATION_MESSAGE("Requested device extension: {}", ext);

		uint32_t extensionsCount = 0;
		uint32_t enabledExtensionsCount = 0;
		
		VK_CHECK_RESULT(vkEnumerateDeviceExtensionProperties( this->physicalDevice, NULL, &extensionsCount, NULL ));
		extensions.properties.device.resize( extensionsCount );
		VK_CHECK_RESULT( vkEnumerateDeviceExtensionProperties( this->physicalDevice, NULL, &extensionsCount, extensions.properties.device.data() ) );
		
		validateRequestedExtensions( extensions.properties.device, requestedExtensions, extensions.supported.device );
	}
	limen::stl::vector<limen::stl::string> deviceExtensions;
	if ( !surfaceless ) deviceExtensions.emplace_back( VK_KHR_SWAPCHAIN_EXTENSION_NAME );
	for ( auto& s : extensions.supported.device ) {
		// swapchain requires the surface instance extension, which surfaceless mode dropped
		if ( surfaceless && s == VK_KHR_SWAPCHAIN_EXTENSION_NAME ) continue;
		VK_VALIDATION_MESSAGE("Enabled device extension: {}", s);
		deviceExtensions.emplace_back( s );
		extensions.enabled.device[s] = true;
	}


	limen::stl::vector<VkDeviceQueueCreateInfo> queueCreateInfos{};
	limen::stl::vector<limen::stl::vector<float>> queuePriorities; // what the queue create infos point at
	planQueues( requestedQueueTypes, queueCreateInfos, queuePriorities );

	// Create the logical device representation
	if ( useSwapChain && !surfaceless ) {
		// If the device will be used for presenting to a display via a swapchain we need to request the swapchain extension
		deviceExtensions.emplace_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	}

	enableRequestedDeviceFeatures( *this );

	auto cDeviceExtensions = limen::string::cStrings( deviceExtensions );

	VkDeviceCreateInfo deviceCreateInfo = {};
	deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	deviceCreateInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());;
	deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
	deviceCreateInfo.pEnabledFeatures = ext::vulkan::settings::requested::featureChain["physicalDevice2"].as<bool>(false) ? nullptr : &enabledFeatures;
	
	VkDeviceGroupDeviceCreateInfo groupDeviceCreateInfo = {};
	groupDeviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_GROUP_DEVICE_CREATE_INFO;
	groupDeviceCreateInfo.physicalDeviceCount = physicalDevices.size();
	groupDeviceCreateInfo.pPhysicalDevices = physicalDevices.data();

	if ( deviceExtensions.size() > 0 ) {
		deviceCreateInfo.enabledExtensionCount = (uint32_t) cDeviceExtensions.size();
		deviceCreateInfo.ppEnabledExtensionNames = cDeviceExtensions.data();
	}

	DeviceFeatureStructs featureStructs;
	chainDeviceFeatures( *this, featureStructs, deviceCreateInfo, groupDeviceCreateInfo );

	if ( vkCreateDevice( this->physicalDevice, &deviceCreateInfo, nullptr, &this->logicalDevice) != VK_SUCCESS ) LIMEN_EXCEPTION("Vulkan error: failed to create logical device!"); 
	VK_REGISTER_HANDLE( this->logicalDevice );

	// the timeline that the uploads signal (see `uploads`)
	if ( featureStructs.physicalDeviceVulkan12Features.timelineSemaphore == VK_TRUE ) {
		VkSemaphoreTypeCreateInfo type{ VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
		type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
		type.initialValue = 0;
		VkSemaphoreCreateInfo createInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
		createInfo.pNext = &type;
		VK_CHECK_RESULT( vkCreateSemaphore( this->logicalDevice, &createInfo, nullptr, &this->uploads.semaphore ) );
		VK_REGISTER_HANDLE( this->uploads.semaphore );
		// and the frames' (see `framesGraphics`), from 0 as their semaphores (a value of a device before them is never signaled)
		for ( auto* frames : { &this->framesGraphics, &this->framesCompute } ) {
			VK_CHECK_RESULT( vkCreateSemaphore( this->logicalDevice, &createInfo, nullptr, &frames->semaphore ) );
			VK_REGISTER_HANDLE( frames->semaphore );
			frames->submitted = {};
		}
	} else LIMEN_MSG_ERROR("Vulkan: no timeline semaphores: what is built from the buffers that were just uploaded is not waited for them, nor what overwrites what a frame reads for the frame");

	{
		ext::vulkan::Enabled payload;
		for ( auto& s : deviceExtensions ) payload.names.emplace_back( s );
		limen::hook::call("vulkan:Device.ExtensionsEnabled", payload);
	}
	{
		const ext::json::Value features = retrieveDeviceFeatures( *this );
		VK_VALIDATION_MESSAGE("{}", features.dump());
		ext::vulkan::Enabled payload;
		for ( const auto& [ name, feature ] : features.items() ) if ( feature["enabled"].as<bool>( false ) ) payload.names.emplace_back( name );
		limen::hook::call("vulkan:Device.FeaturesEnabled", payload);
	}
}

void ext::vulkan::Device::setupQueues() {
	[[maybe_unused]] auto& device = *this;
	// Create command pool
	getCommandPool( QueueEnum::GRAPHICS );
	getCommandPool( QueueEnum::COMPUTE );
	getCommandPool( QueueEnum::TRANSFER );
	// Set queue
	{
		VK_VALIDATION_MESSAGE("Graphics queue: family={}, index={}", device.queueFamilyIndices.graphics, device.queueIndices.graphics );
		VK_VALIDATION_MESSAGE("Compute queue: family={}, index={}", device.queueFamilyIndices.compute, device.queueIndices.compute );
		VK_VALIDATION_MESSAGE("Transfer queue: family={}, index={}", device.queueFamilyIndices.transfer, device.queueIndices.transfer );
		VK_VALIDATION_MESSAGE("Present queue: family={}, index={}", device.queueFamilyIndices.present, device.queueIndices.present );
		VK_VALIDATION_MESSAGE("Acquire queue: family={}, index={}", device.queueFamilyIndices.acquire, device.queueIndices.acquire );

		getQueue( QueueEnum::GRAPHICS );
		getQueue( QueueEnum::PRESENT );
		getQueue( QueueEnum::COMPUTE );
		getQueue( QueueEnum::TRANSFER );
		getQueue( QueueEnum::ACQUIRE );
	}
}

void ext::vulkan::Device::chooseColorFormat() {
	[[maybe_unused]] auto& device = *this;
	if ( surfaceless ) {
		// no surface (no display) to query formats from: sRGB
		ext::vulkan::settings::formats::color = VK_FORMAT_B8G8R8A8_SRGB;
		ext::vulkan::settings::formats::colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	} else {
		limen::stl::vector<VkSurfaceFormatKHR> formats;
		uint32_t formatCount; vkGetPhysicalDeviceSurfaceFormatsKHR( this->physicalDevice, device.surface, &formatCount, nullptr);
		formats.resize( formatCount );
		vkGetPhysicalDeviceSurfaceFormatsKHR( this->physicalDevice, device.surface, &formatCount, formats.data() );

		// the configured format (renderer.json formats.color: R16G16B16A16_SFLOAT, an HDR display's scRGB) where the surface has it, else an
		// 8-bit UNORM one of the sRGB colour space (the blit encodes it, and the Gui's layer is blended over the frame in sRGB values, as
		// OpenGL's is), else the surface's first; the blit writes for whichever it is (formats::encoding)
		const VkSurfaceFormatKHR* chosen = nullptr;
		const auto find = [&]( VkFormat format, bool srgb ) {
			for ( const auto& surfaceFormat : formats ) if ( surfaceFormat.format == format && ( !srgb || surfaceFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ) ) return &surfaceFormat;
			return (const VkSurfaceFormatKHR*) nullptr;
		};
		if ( formats.empty() || ( formatCount == 1 && formats[0].format == VK_FORMAT_UNDEFINED ) ) {
			// (no preference)
			ext::vulkan::settings::formats::color = VK_FORMAT_B8G8R8A8_UNORM;
			ext::vulkan::settings::formats::colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
		} else {
			// (window.display.hdr off: the configured format only in the sRGB colour space, not an HDR one)
			const bool hdr = limen::renderer::settings::display.hdr;
			if ( !( chosen = find( (VkFormat) ext::vulkan::settings::formats::color, !hdr ) ) && !( chosen = find( VK_FORMAT_B8G8R8A8_UNORM, true ) ) && !( chosen = find( VK_FORMAT_R8G8B8A8_UNORM, true ) ) ) chosen = &formats[0];
			ext::vulkan::settings::formats::color = chosen->format;
			ext::vulkan::settings::formats::colorSpace = chosen->colorSpace;
		}
	}
	static const char* encodings[] = { "linear, its format encodes sRGB", "sRGB, encoded by the blit", "scRGB, linear", "HDR10 PQ" };
	LIMEN_MSG_INFO( "Swapchain: format {}, colour space {}: {}", (int) ext::vulkan::settings::formats::color, (int) ext::vulkan::settings::formats::colorSpace, encodings[ext::vulkan::settings::formats::encoding()] );
}
uint32_t ext::vulkan::settings::formats::encoding() {
	switch ( (int) ext::vulkan::settings::formats::colorSpace ) {
		case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT: return 2;
		case VK_COLOR_SPACE_HDR10_ST2084_EXT: return 3;
		default: break;
	}
	switch ( (int) ext::vulkan::settings::formats::color ) {
		case VK_FORMAT_B8G8R8A8_SRGB: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_A8B8G8R8_SRGB_PACK32: case VK_FORMAT_R8G8B8_SRGB: case VK_FORMAT_B8G8R8_SRGB: return 0;
		default: return 1;
	}
}

void ext::vulkan::Device::chooseDepthFormat() {
	[[maybe_unused]] auto& device = *this;
	// Since all depth formats may be optional, we need to find a suitable depth format to use
	// Start with the highest precision packed format
	limen::stl::vector<VkFormat> depthFormats = {
		VK_FORMAT_D32_SFLOAT_S8_UINT,
		VK_FORMAT_D32_SFLOAT,
		VK_FORMAT_D24_UNORM_S8_UINT,
		VK_FORMAT_D16_UNORM_S8_UINT,
		VK_FORMAT_D16_UNORM,
		ext::vulkan::settings::formats::depth
	};

	for ( auto& format : depthFormats ) {
		VkFormatProperties formatProps;
		vkGetPhysicalDeviceFormatProperties( this->physicalDevice, format, &formatProps );
		// Format must support depth stencil attachment for optimal tiling
		if (formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
			ext::vulkan::settings::formats::depth = format;
		}
	}
}

namespace {
	std::mutex pipelineCacheMutex;
}
void ext::vulkan::Device::savePipelineCache() {
	if ( !this->pipelineCache ) return;
	std::lock_guard<std::mutex> lock( pipelineCacheMutex );
	const auto started = std::chrono::steady_clock::now();
	size_t size{};
	VK_CHECK_RESULT(vkGetPipelineCacheData(this->logicalDevice, this->pipelineCache, &size, NULL));
	if ( size == 0 || size == this->pipelineCacheSaved ) return;

	// pipelines are created meanwhile and the cache is internally synchronized: it grew since its size was asked (VK_INCOMPLETE, not an error), ask again with room
	limen::stl::vector<uint8_t> data;
	VkResult result = VK_INCOMPLETE;
	for ( size_t attempt = 0; result == VK_INCOMPLETE && attempt < 8; ++attempt ) {
		data.resize( size );
		result = vkGetPipelineCacheData(this->logicalDevice, this->pipelineCache, &size, data.data());
		if ( result == VK_INCOMPLETE ) size += size / 4 + 4096;
	}
	if ( result == VK_INCOMPLETE ) return; // the next save has it
	VK_CHECK_RESULT(result);
	data.resize( size );

	limen::io::write( "user://cache/vulkan/cache.bin", data );
	this->pipelineCacheSaved = size;
	LIMEN_MSG_DEBUG_IN(Render, "Saved the pipeline cache: {} MiB in {} ms", size >> 20, std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - started ).count());
}
void ext::vulkan::Device::savePipelineCacheAsync() {
	if ( !this->pipelineCache ) return;
	ext::vulkan::async::schedule( this, "pipeline cache", [this]{
		this->savePipelineCache();
		return true;
	} );
}

void ext::vulkan::Device::createPipelineCache() {
	[[maybe_unused]] auto& device = *this;
	VkPipelineCacheCreateInfo pipelineCacheCreateInfo = {};
	pipelineCacheCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
	
	limen::stl::vector<uint8_t> buffer;
	// read from cache on disk
	if ( limen::io::exists( "user://cache/vulkan/cache.bin" ) ) {
		limen::io::readAsBuffer( buffer, "user://cache/vulkan/cache.bin" );
		pipelineCacheCreateInfo.initialDataSize = buffer.size();
		pipelineCacheCreateInfo.pInitialData	= buffer.data();
	}

	VK_CHECK_RESULT(vkCreatePipelineCache( device, &pipelineCacheCreateInfo, nullptr, &this->pipelineCache));
	VK_REGISTER_HANDLE( this->pipelineCache );
}

void ext::vulkan::Device::createAllocator() {
	[[maybe_unused]] auto& device = *this;
/*
	VmaAllocatorCreateInfo allocatorInfo = {};
	allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
	allocatorInfo.physicalDevice = physicalDevice;
	allocatorInfo.instance = instance;
	allocatorInfo.device = logicalDevice;

	allocatorInfo.frameInUseCount = 1;
	vmaCreateAllocator(&allocatorInfo, &allocator);
*/
	VmaVulkanFunctions vulkanFunctions = {};
	vulkanFunctions.vkGetInstanceProcAddr = &vkGetInstanceProcAddr;
	vulkanFunctions.vkGetDeviceProcAddr = &vkGetDeviceProcAddr;
	 
	VmaAllocatorCreateInfo allocatorInfo = {};
	allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_2;
	allocatorInfo.physicalDevice = physicalDevice;
	allocatorInfo.instance = instance;
	allocatorInfo.device = logicalDevice;
	allocatorInfo.pVulkanFunctions = &vulkanFunctions;

	if ( ext::vulkan::settings::version <= 1.0 ) allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_0;
	else if ( ext::vulkan::settings::version <= 1.1 ) allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_1;
	else if ( ext::vulkan::settings::version <= 1.2 ) allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_2;
//	else if ( ext::vulkan::settings::version <= 1.3 ) allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;

	if ( ext::vulkan::settings::invariant::deviceAddressing ) {
		allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
	} else {
		allocatorInfo.flags = 0;
	}
	if ( ext::vulkan::settings::experimental::memoryBudgetBit ) {
		LIMEN_MSG_DEBUG_IN(Render, "MEMORY BUDGET BIT SET");
		allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
	}

	LIMEN_MSG_DEBUG_IN(Render, "Allocator flags: {}", allocatorInfo.flags);
	 
	vmaCreateAllocator(&allocatorInfo, &allocator);
	VK_REGISTER_HANDLE( allocator );
}

void ext::vulkan::Device::loadFunctions() {
	[[maybe_unused]] auto& device = *this;
	{
		descriptorLayouts.device = logicalDevice;
		descriptorAllocator.initialize( logicalDevice );
	}

	{
		vkGetBufferDeviceAddressKHR = reinterpret_cast<PFN_vkGetBufferDeviceAddressKHR>(vkGetDeviceProcAddr(device, "vkGetBufferDeviceAddressKHR"));
		vkCmdBuildAccelerationStructuresKHR = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(device, "vkCmdBuildAccelerationStructuresKHR"));
		vkBuildAccelerationStructuresKHR = reinterpret_cast<PFN_vkBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(device, "vkBuildAccelerationStructuresKHR"));
		vkCreateAccelerationStructureKHR = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkCreateAccelerationStructureKHR"));
		vkDestroyAccelerationStructureKHR = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkDestroyAccelerationStructureKHR"));
		vkGetAccelerationStructureBuildSizesKHR = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(vkGetDeviceProcAddr(device, "vkGetAccelerationStructureBuildSizesKHR"));
		vkGetAccelerationStructureDeviceAddressKHR = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(vkGetDeviceProcAddr(device, "vkGetAccelerationStructureDeviceAddressKHR"));
		vkCmdWriteAccelerationStructuresPropertiesKHR = reinterpret_cast<PFN_vkCmdWriteAccelerationStructuresPropertiesKHR>(vkGetDeviceProcAddr(device, "vkCmdWriteAccelerationStructuresPropertiesKHR"));
		vkCmdCopyAccelerationStructureKHR = reinterpret_cast<PFN_vkCmdCopyAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkCmdCopyAccelerationStructureKHR"));
		
		if ( extensions.enabled.device["VK_NV_device_diagnostic_checkpoints"] ) {
			vkCmdSetCheckpointNV = reinterpret_cast<PFN_vkCmdSetCheckpointNV>(vkGetDeviceProcAddr(device, "vkCmdSetCheckpointNV"));
			vkGetQueueCheckpointDataNV = reinterpret_cast<PFN_vkGetQueueCheckpointDataNV>(vkGetDeviceProcAddr(device, "vkGetQueueCheckpointDataNV"));
		}
	}
}

void ext::vulkan::Device::initialize() {
	this->queueLocks = std::make_unique<QueueLocks>();

	auto instanceLayers = requestInstanceLayers();
	enumerateInstanceExtensions();
	createInstance( instanceLayers );
	setupDebugMessenger();
	if ( !surfaceless ) ext::vulkan::createSurface( instance, window->native(), surface );

	limen::stl::vector<VkPhysicalDevice> physicalDevices;
	pickPhysicalDevice( physicalDevices );
	queryPhysicalDevice();
	createLogicalDevice( physicalDevices );

	setupQueues();
	chooseColorFormat();
	chooseDepthFormat();
	createPipelineCache();
	createAllocator();
	loadFunctions();
}

void ext::vulkan::Device::destroy() {
	for ( auto& pair_1 : this->transient.commandBuffers ) {
		for ( auto& pair : pair_1.second ) {
			for ( auto& commandBuffer : pair.second.commandBuffers ) {
				vkFreeCommandBuffers(logicalDevice, getCommandPool( pair_1.first, pair.first ), 1, &commandBuffer);
				VK_UNREGISTER_HANDLE( commandBuffer );
				commandBuffer = VK_NULL_HANDLE;
			}
			for ( auto& fence : pair.second.fences ) {
				vkDestroyFence( this->logicalDevice, fence, nullptr );
				VK_UNREGISTER_HANDLE( fence );
				fence = VK_NULL_HANDLE;
			}
		}
	}
	for ( auto& buffer : this->transient.buffers ) {
		buffer.destroy(false);
	}
	while ( !this->reusable.fences.empty() ) {
		VkFence fence = this->reusable.fences.top();
		this->reusable.fences.pop();

		vkDestroyFence( this->logicalDevice, fence, nullptr );
		VK_UNREGISTER_HANDLE( fence );
	}
	for ( auto& [queueType, threadMap] : this->reusable.commandBuffers) {
		for ( auto& [threadId, pool] : threadMap) {
			VkCommandPool commandPool = getCommandPool(queueType, threadId);
			if ( pool.empty() ) continue;
			limen::stl::vector<VkCommandBuffer> buffersToFree;
			buffersToFree.reserve(pool.size());
			while ( !pool.empty() ) {
				VkCommandBuffer cmd = pool.top();
				pool.pop();
				VK_UNREGISTER_HANDLE(cmd);
				buffersToFree.push_back(cmd);
			}

			vkFreeCommandBuffers( logicalDevice, commandPool, static_cast<uint32_t>(buffersToFree.size()), buffersToFree.data() );
		}
	}
	if ( this->pipelineCache ) {
		ext::vulkan::async::cancel( this );
		this->savePipelineCache();

		vkDestroyPipelineCache( this->logicalDevice, this->pipelineCache, nullptr );
		VK_UNREGISTER_HANDLE( this->pipelineCache );
		this->pipelineCache = nullptr;
	}

	for ( auto& pair : Pipeline::pipelines ) pair.second.destroy();
	Pipeline::pipelines.clear();

	// what was retired, which nothing is running on any more
	for ( auto& r : this->retired ) {
		if ( r.handle != VK_NULL_HANDLE ) {
			ext::vulkan::vkDestroyAccelerationStructureKHR( this->logicalDevice, r.handle, nullptr );
			VK_UNREGISTER_HANDLE( r.handle );
		}
		r.buffer.destroy(false);
	}
	this->retired.clear();

	for ( auto& buffer : this->transient.buffers ) {
		buffer.destroy(false);
	}
	this->transient.buffers.clear();

	// deferred texture destroys (e.g. the empty textures) that outlived the last flush
	for ( auto& texture : this->transient.textures ) {
		texture.destroy(false);
	}
	this->transient.textures.clear();

	descriptorLayouts.destroy();
	descriptorAllocator.destroy();

	for ( auto& pair : this->commandPool.graphics.container() ) {
		vkDestroyCommandPool( this->logicalDevice, pair.second, nullptr );
		VK_UNREGISTER_HANDLE( pair.second );
		pair.second = VK_NULL_HANDLE;
	}
	for ( auto& pair : this->commandPool.compute.container() ) {
		vkDestroyCommandPool( this->logicalDevice, pair.second, nullptr );
		VK_UNREGISTER_HANDLE( pair.second );
		pair.second = VK_NULL_HANDLE;
	}
	for ( auto& pair : this->commandPool.transfer.container() ) {
		vkDestroyCommandPool( this->logicalDevice, pair.second, nullptr );
		VK_UNREGISTER_HANDLE( pair.second );
		pair.second = VK_NULL_HANDLE;
	}
	// the VMA allocator must die while the device is still alive, and only once every allocation it owns has been freed
	if ( allocator ) {
		VmaTotalStatistics statistics = {};
		vmaCalculateStatistics( allocator, &statistics );
		uint32_t allocationCount = 0;
		for ( auto& detail : statistics.memoryType ) allocationCount += detail.statistics.allocationCount;
		if ( allocationCount > 0 ) {
			LIMEN_MSG_DEBUG_IN(Memory, "VMA allocator still owns {} allocations at shutdown", allocationCount );
		}
		vmaDestroyAllocator( allocator );
		VK_UNREGISTER_HANDLE( allocator );
		allocator = nullptr;
	}

	for ( auto* frames : { &this->framesGraphics, &this->framesCompute } ) if ( frames->semaphore != VK_NULL_HANDLE ) {
		vkDestroySemaphore( this->logicalDevice, frames->semaphore, nullptr );
		VK_UNREGISTER_HANDLE( frames->semaphore );
		frames->semaphore = VK_NULL_HANDLE;
	}
	if ( this->uploads.semaphore != VK_NULL_HANDLE ) {
		vkDestroySemaphore( this->logicalDevice, this->uploads.semaphore, nullptr );
		VK_UNREGISTER_HANDLE( this->uploads.semaphore );
		this->uploads.semaphore = VK_NULL_HANDLE;
		this->uploads.submitted.value = 0;
	}
	if ( this->logicalDevice ) {
		vkDestroyDevice( this->logicalDevice, nullptr );
		VK_UNREGISTER_HANDLE( this->logicalDevice );
		this->logicalDevice = nullptr;
	}
	if ( this->surface ) {
		vkDestroySurfaceKHR( this->instance, this->surface, nullptr );
		VK_UNREGISTER_HANDLE( this->surface );
		this->surface = nullptr;
	}
	if ( this->debugMessenger ) {
		DestroyDebugUtilsMessengerEXT( this->instance, this->debugMessenger, nullptr );
		this->debugMessenger = nullptr;
	}
	if ( this->instance ) {
		vkDestroyInstance( this->instance, nullptr );
		VK_UNREGISTER_HANDLE( this->instance );
		this->instance = nullptr;
	}
}

// descriptor pools need external sync, a double push to usedPools freed one twice at teardown
namespace {
	std::mutex descriptorAllocatorMutex;
}

void ext::vulkan::Device::releaseCheckpoint( VkCommandBuffer commandBuffer ) {
	std::lock_guard<std::mutex> lock( ::checkpointMutex );
	auto it = this->checkpoints.find( commandBuffer );
	if ( it == this->checkpoints.end() ) return;
	limen::checkpoint::deallocate( it->second );
	this->checkpoints.erase( it );
}

void ext::vulkan::DescriptorAllocator::initialize(VkDevice inDevice) {
	std::lock_guard<std::mutex> lock( descriptorAllocatorMutex );
	device = inDevice;
	currentPool = createPool();
}

void ext::vulkan::DescriptorAllocator::reserve( const VkDescriptorSetLayoutBinding* bindings, size_t count ) {
	std::lock_guard<std::mutex> lock( descriptorAllocatorMutex );
	limen::stl::unordered_map<VkDescriptorType, uint32_t> total;
	for ( size_t i = 0; i < count; ++i ) total[bindings[i].descriptorType] += bindings[i].descriptorCount;
	for ( auto& [ type, n ] : total ) perSet[type] = std::max( perSet[type], n );
}

VkDescriptorSetLayout ext::vulkan::DescriptorLayoutCache::get( DescriptorAllocator& allocator, const limen::stl::vector<VkDescriptorSetLayoutBinding>& bindings, const limen::stl::vector<VkDescriptorBindingFlags>& flags, bool updateAfterBind ) {
	limen::stl::vector<size_t> order( bindings.size() );
	for ( size_t i = 0; i < order.size(); ++i ) order[i] = i;
	std::sort( order.begin(), order.end(), [&]( size_t a, size_t b ){ return bindings[a].binding < bindings[b].binding; } );
	limen::stl::string key = updateAfterBind ? "u" : "n";
	for ( size_t i : order ) {
		const auto& b = bindings[i];
		LIMEN_ASSERT_MSG( !b.pImmutableSamplers, "descriptor layouts with immutable samplers are not cached" );
		const uint32_t words[5] = { b.binding, (uint32_t) b.descriptorType, b.descriptorCount, (uint32_t) b.stageFlags, (uint32_t) flags[i] };
		key.append( (const char*) words, sizeof(words) );
	}

	static std::mutex mutex;
	{
		std::lock_guard<std::mutex> lock( mutex );
		auto it = layouts.find( key );
		if ( it != layouts.end() ) return it->second;
	}

	limen::stl::vector<VkDescriptorSetLayoutBinding> ordered; ordered.reserve( bindings.size() );
	limen::stl::vector<VkDescriptorBindingFlags> orderedFlags; orderedFlags.reserve( bindings.size() );
	for ( size_t i : order ) { ordered.emplace_back( bindings[i] ); orderedFlags.emplace_back( flags[i] ); }

	VkDescriptorSetLayoutBindingFlagsCreateInfo layoutBindingFlags = {};
	layoutBindingFlags.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
	layoutBindingFlags.bindingCount = orderedFlags.size();
	layoutBindingFlags.pBindingFlags = orderedFlags.data();
	VkDescriptorSetLayoutCreateInfo info = ext::vulkan::initializers::descriptorSetLayoutCreateInfo( ordered.data(), ordered.size() );
	if ( updateAfterBind ) info.flags |= VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
	info.pNext = &layoutBindingFlags;

	VkDescriptorSetLayout layout = VK_NULL_HANDLE;
	VK_CHECK_RESULT(vkCreateDescriptorSetLayout( device, &info, nullptr, &layout ));
	VK_REGISTER_HANDLE( layout );
	allocator.reserve( ordered.data(), ordered.size() );

	std::lock_guard<std::mutex> lock( mutex );
	auto [ it, inserted ] = layouts.emplace( key, layout );
	if ( !inserted ) { vkDestroyDescriptorSetLayout( device, layout, nullptr ); VK_UNREGISTER_HANDLE( layout ); }
	return it->second;
}

void ext::vulkan::DescriptorLayoutCache::destroy() {
	for ( auto& [ _, layout ] : layouts ) {
		vkDestroyDescriptorSetLayout( device, layout, nullptr );
		VK_UNREGISTER_HANDLE( layout );
	}
	layouts.clear();
}

void ext::vulkan::DescriptorAllocator::destroy() {
	std::lock_guard<std::mutex> lock( descriptorAllocatorMutex );
	if ( currentPool ) vkDestroyDescriptorPool(device, currentPool, nullptr);
	currentPool = VK_NULL_HANDLE;
	for ( auto p : usedPools ) vkDestroyDescriptorPool(device, p, nullptr);
	usedPools.clear();
}

VkDescriptorPool ext::vulkan::DescriptorAllocator::createPool() {
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT | VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
	poolInfo.maxSets = 1000;
	limen::stl::vector<VkDescriptorPoolSize> sizes = poolSizes;
	for ( auto& size : sizes ) {
		auto it = perSet.find( size.type );
		if ( it != perSet.end() ) size.descriptorCount = std::max( size.descriptorCount, it->second * SETS_PER_POOL_OF_LARGEST );
	}
	poolInfo.poolSizeCount = (uint32_t) sizes.size();
	poolInfo.pPoolSizes = sizes.data();

	VkDescriptorPool pool;
	VK_CHECK_RESULT(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool));
	return pool;
}

bool ext::vulkan::DescriptorAllocator::allocate( VkDescriptorSet* set, VkDescriptorSetLayout layout, uint32_t variableCount ) {
	std::lock_guard<std::mutex> lock( descriptorAllocatorMutex );
	if ( currentPool == VK_NULL_HANDLE ) currentPool = createPool();

	VkDescriptorSetAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = currentPool;
	allocInfo.descriptorSetCount = 1;
	allocInfo.pSetLayouts = &layout;
	VkDescriptorSetVariableDescriptorCountAllocateInfo variable = {};
	if ( variableCount > 0 ) {
		variable.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
		variable.descriptorSetCount = 1; variable.pDescriptorCounts = &variableCount;
		allocInfo.pNext = &variable;
	}

	VkResult result = vkAllocateDescriptorSets(device, &allocInfo, set);

	if ( result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL ) {
		usedPools.emplace_back(currentPool);
		currentPool = createPool();
		allocInfo.descriptorPool = currentPool;

		result = vkAllocateDescriptorSets(device, &allocInfo, set);
	}

	return result == VK_SUCCESS;
}

const limen::property::Table& ext::vulkan::Enabled::properties() {
	using Self = ext::vulkan::Enabled;
	static const auto table = limen::property::table<Self>( "enabled", {
		LIMEN_PROPERTY( names, "names", "what was enabled, by name" ),
	} );
	return table;
}

#endif