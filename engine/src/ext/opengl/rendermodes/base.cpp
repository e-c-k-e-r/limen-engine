#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/rendermodes/base.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/graphic.h>
#include <limen/ext/opengl/rendertarget.h>

const limen::stl::string ext::opengl::BaseRenderMode::getType() const {
	return "Swapchain";
}
void ext::opengl::BaseRenderMode::createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics ) {

}

void ext::opengl::BaseRenderMode::initialize( Device& device ) {
	this->metadata.name = "Swapchain";
	auto windowSize = device.window->getSize();
	this->width = windowSize.x;
	this->height = windowSize.y;



	ext::opengl::RenderMode::initialize( device );
}

void ext::opengl::BaseRenderMode::tick() {
	if ( ext::opengl::states::resized ) {
		auto windowSize = device->window->getSize();
		this->width = windowSize.x;
		this->height = windowSize.y;
		this->rebuild = true;
	}
	ext::opengl::RenderMode::tick();
}
void ext::opengl::BaseRenderMode::render() {
}

void ext::opengl::BaseRenderMode::destroy() {
	ext::opengl::RenderMode::destroy();
}

#endif