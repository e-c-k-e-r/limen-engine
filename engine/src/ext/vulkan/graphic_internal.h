#pragma once

// shared by the files of a Vulkan graphic (graphic, pipeline, descriptorset, material, accelerationstructure), not public

#include <shared_mutex>

#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/camera/camera.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/memory/memcpy.h>

namespace graphicdetail {
	extern std::shared_mutex pipelineMapMutex;
	// same for Graphic::descriptorSets (TSAN: initializeDescriptorSet inserting while another thread looked up)
	extern std::shared_mutex descriptorSetMapMutex;
}

#define VK_DEBUG_VALIDATION_MESSAGE(...)\
	VK_VALIDATION_MESSAGE(__VA_ARGS__);

