#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/rendertarget.h>
#include <limen/ext/opengl/initializers.h>

void ext::opengl::RenderTarget::addPass( GLhandle(VkPipelineStageFlags) stage, GLhandle(VkAccessFlags) access, const limen::stl::vector<size_t>& colors, const limen::stl::vector<size_t>& inputs, const limen::stl::vector<size_t>& resolves, size_t depth, bool autoBuildPipeline ) {
}
size_t ext::opengl::RenderTarget::attach( const Attachment::Descriptor& descriptor, Attachment* attachment ) {
	return attachments.size()-1;
}
void ext::opengl::RenderTarget::initialize( Device& device ) {
}

void ext::opengl::RenderTarget::destroy() {
}

#endif