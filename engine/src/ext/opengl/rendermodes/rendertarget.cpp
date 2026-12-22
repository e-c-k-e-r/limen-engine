#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/rendermodes/rendertarget.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/graphic.h>

const limen::stl::string ext::opengl::RenderTargetRenderMode::getType() const {
	return "RenderTarget";
}

ext::opengl::GraphicDescriptor ext::opengl::RenderTargetRenderMode::bindGraphicDescriptor( const ext::opengl::GraphicDescriptor& reference, size_t pass ) {
	ext::opengl::GraphicDescriptor descriptor = ext::opengl::RenderMode::bindGraphicDescriptor(reference, pass);

	descriptor.depth.write = true;
	descriptor.depth.test = false;

	// invalidate
	if ( metadata.target != "" && descriptor.renderMode != this->getName() && descriptor.renderMode != metadata.target ) {
		descriptor.invalidated = true;
	} else {
		descriptor.renderMode = this->getName();
	}
	return descriptor;
}

void ext::opengl::RenderTargetRenderMode::initialize( Device& device ) {
	ext::opengl::RenderMode::initialize( device );
	this->setTarget( this->getName() );
}

void ext::opengl::RenderTargetRenderMode::tick() {
	ext::opengl::RenderMode::tick();
}
void ext::opengl::RenderTargetRenderMode::destroy() {
	ext::opengl::RenderMode::destroy();
}
void ext::opengl::RenderTargetRenderMode::render() {
	ext::opengl::RenderMode::render();
}
void ext::opengl::RenderTargetRenderMode::pipelineBarrier( GLhandle(VkCommandBuffer) commandBuffer, uint8_t state ) {
}
void ext::opengl::RenderTargetRenderMode::createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics ) {
	float width = this->width > 0 ? this->width : ext::opengl::settings::width;
	float height = this->height > 0 ? this->height : ext::opengl::settings::height;

	auto& commands = getCommands();	
	commands.start(); {
		if ( !ext::opengl::hasRenderMode("", true) ) {		
			CommandBuffer::InfoClear clearCommandInfo = {};
			clearCommandInfo.type = enums::Command::CLEAR;
			clearCommandInfo.color = {0.0f, 0.0f, 0.0f, 0.0f};
			clearCommandInfo.depth = 1.0f;
			clearCommandInfo.bits = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
			commands.record(clearCommandInfo);
		}
		
		CommandBuffer::InfoViewport viewportCommandInfo = {};
		viewportCommandInfo.type = enums::Command::VIEWPORT;
		viewportCommandInfo.corner = pod::Vector2ui{0, 0};
		viewportCommandInfo.size = pod::Vector2ui{width, height};
		commands.record(viewportCommandInfo);

		size_t currentSubpass = 0;
		size_t currentPass = 0;
		size_t currentDraw = 0;
		for ( auto graphic : graphics ) {
			if ( graphic->descriptor.renderMode != this->getTarget() ) continue;
			GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
			if ( descriptor.invalidated ) continue;
			graphic->record( commands, descriptor, currentPass, currentDraw++ );
		}
		for ( auto& overlay : overlays ) commands.record( overlay );
	} commands.end();
}

#endif