#pragma once

#include <limen/config.h>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <typeinfo>
#include <cassert>
#include <mutex>

#define VK_VALIDATION_MESSAGE(...) if ( ext::vulkan::settings::validation::messages ) LIMEN_MSG("VULKAN", __VA_ARGS__);

// a lost device (the driver reset it, or a wait ran out: a hang) is not an abort: the renderer is recreated at the next frame (ext::vulkan::deviceLost, limen::renderer::lost)
#define VK_CHECK_QUEUE_CHECKPOINT(QUEUE, RES) {\
	if ( RES == VK_ERROR_DEVICE_LOST ) LIMEN_MSG_ERROR( "ERROR_DEVICE_LOST detected, retrieving checkpoint:\n{}", ext::vulkan::retrieveCheckpoint(QUEUE) );\
	if ( RES != VK_SUCCESS && !ext::vulkan::deviceLost( RES ) ) LIMEN_EXCEPTION("{}", ext::vulkan::errorString( RES ));\
}
#define VK_CHECK_RESULT(f) { VkResult res = (f); if ( res != VK_SUCCESS && !ext::vulkan::deviceLost( res ) ) LIMEN_EXCEPTION("{}", ext::vulkan::errorString( res )); }

#define VK_FLAGS_NONE 0
#define VK_DEFAULT_FENCE_TIMEOUT ext::vulkan::settings::defaultTimeout
#define VK_DEFAULT_STAGE_BUFFERS ext::vulkan::settings::defaultStageBuffers
#define VK_DEFAULT_DEFER_BUFFER_DESTROY ext::vulkan::settings::defaultDeferBufferDestroy
#define VK_DEFAULT_COMMAND_BUFFER_IMMEDIATE ext::vulkan::settings::defaultCommandBufferImmediate
#define VK_UBO_USE_N_BUFFERS ext::vulkan::settings::nBufferedUbos
#define VK_USE_MULTIVIEW 1

namespace ext {
	namespace vulkan {
		namespace settings {
			extern LIMEN_API bool defaultStageBuffers;
			extern LIMEN_API bool defaultDeferBufferDestroy;
			extern LIMEN_API bool defaultCommandBufferImmediate;
			extern LIMEN_API bool nBufferedUbos;
		}
	}
}