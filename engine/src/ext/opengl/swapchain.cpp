#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/swapchain.h>
#include <limen/ext/opengl/initializers.h>

GLhandle(VkResult) ext::opengl::Swapchain::acquireNextImage( uint32_t* imageIndex, GLhandle(VkSemaphore) presentCompleteSemaphore ) {
	return false;
}

GLhandle(VkResult) ext::opengl::Swapchain::queuePresent( GLhandle(VkQueue) queue, uint32_t imageIndex, GLhandle(VkSemaphore) waitSemaphore ) {
	return false;
}

void ext::opengl::Swapchain::initialize( Device& device ) {
}

void ext::opengl::Swapchain::destroy() {
}

#endif