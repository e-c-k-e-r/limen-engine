#if UF_USE_VULKAN

#include <uf/ext/vulkan/vulkan.h>
#include <uf/ext/vulkan/rendermodes/rendertarget.h>
#include "../backend.h"
#include <uf/ext/vulkan/initializers.h>
#include <uf/utils/window/window.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/ext/vulkan/graphic.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/ext.h>
#include <uf/utils/io/fmt.h>
#include <uf/ext/openvr/openvr.h>

const uf::stl::string ext::vulkan::RenderTargetRenderMode::getType() const {
	return "RenderTarget";
}

ext::vulkan::GraphicDescriptor ext::vulkan::RenderTargetRenderMode::bindGraphicDescriptor( const ext::vulkan::GraphicDescriptor& reference, size_t pass ) {
	ext::vulkan::GraphicDescriptor descriptor = ext::vulkan::RenderMode::bindGraphicDescriptor(reference, pass);
	if ( metadata.type == "depth" ) descriptor.cullMode = VK_CULL_MODE_NONE;
	return descriptor;
}

void ext::vulkan::RenderTargetRenderMode::initialize( Device& device ) {
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	
	ext::vulkan::RenderMode::initialize( device );

	// a shadow map draws the graphics that name no render mode
	// the light said so on its tick, before this is called in the frame it is registered, and a pass recorded for a name no graphic has draws nothing
	this->setTarget( metadata.type == "depth" ? uf::stl::string("") : this->getName() );
	uint8_t msaa = ext::vulkan::sampleCount(metadata.samples);
	if ( metadata.subpasses == 0 ) metadata.subpasses = 1;
	renderTarget.device = &device;
	renderTarget.views = metadata.views;
	
	//
	if ( metadata.type == "depth" ) {
		this->metadata.buffers["camera"] = this->initializeBuffer( (const void*) nullptr, sizeof(pod::Camera::Viewports), ext::vulkan::enums::Buffer::UNIFORM );
	}

	if ( metadata.type == "depth" ) {
		struct {
			size_t depth;
		} attachments = {};

		attachments.depth = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			/*.format = */ ext::vulkan::settings::formats::depth,
			/*.layout = */ VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
			/*.usage = */ VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			/*.blend = */ false,
			/*.samples = */ 1,
		});
		metadata.attachments["depth"] = attachments.depth;

		for ( size_t currentPass = 0; currentPass < metadata.subpasses; ++currentPass ) {
			renderTarget.addPass(
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				{},
				{},
				{},
				attachments.depth,
				currentPass,
				true
			);
		}
	} else {
		struct {
			size_t color, depth;
		} attachments = {};

		attachments.color = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			/*.format = */VK_FORMAT_R8G8B8A8_UNORM,
			/*.layout = */VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
			/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
			/*.blend = */true,
			/*.samples = */msaa,
			/*.mips = */1, // the descriptor is filled positionally (mips sits before screenshottable)
			/*.screenshottable = */true, // the screenshot command reads this: TRANSFER_SRC, real (not tile) memory, and a store op, or the copy reads discarded pixels
		});
		attachments.depth = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			/*.format = */ ext::vulkan::settings::formats::depth,
			/*.layout = */ VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
			/*.usage = */ VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			/*.blend = */ false,
			/*.samples = */ 1,
		});

		metadata.attachments["color"] = attachments.color;
		metadata.attachments["depth"] = attachments.depth;

		for ( size_t currentPass = 0; currentPass < metadata.subpasses; ++currentPass ) {
			renderTarget.addPass(
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				{ attachments.color },
				{},
				{},
				attachments.depth,
				0,
				true
			);
		}
	}

	renderTarget.initialize( device );

	if ( blitter.process ) {
		uf::Mesh mesh;
		mesh.vertex.count = 3;

		blitter.device = &device;
		blitter.material.device = &device;
		blitter.initializeMesh( mesh );
		{
			uf::stl::string vertexShaderFilename = uf::io::root+"/shaders/display/renderTarget/vert.spv";
			uf::stl::string fragmentShaderFilename = uf::io::root+"/shaders/display/renderTarget/frag.spv";
			if ( settings::pipelines::postProcess ) fragmentShaderFilename = uf::string::replace( fragmentShaderFilename, "frag", "postProcess.frag" );
			blitter.material.initializeShaders({
				{uf::io::resolveURI(vertexShaderFilename), VK_SHADER_STAGE_VERTEX_BIT},
				{uf::io::resolveURI(fragmentShaderFilename), VK_SHADER_STAGE_FRAGMENT_BIT}
			});
		}

		if ( metadata.type == ext::vulkan::settings::pipelines::names::rt ) {
			// handled by its rendermode
		} else {	
			auto& shader = blitter.material.getShader("fragment");
			for ( auto i = 0; i < renderTarget.attachments.size(); ++i ) {
				if ( !(renderTarget.attachments[i].descriptor.usage & VK_IMAGE_USAGE_SAMPLED_BIT) ) continue;

				for ( auto& pair : metadata.attachments ) {
					if ( pair.second != i ) continue;
					shader.aliasAttachment(pair.first, this);
					break;
				}
			}
		}
	#if UF_USE_OPENVR
		if ( ext::openvr::enabled && metadata.vr ) {
			uf::stl::string vertexShaderFilename = uf::io::resolveURI(FMT_FORMAT("{}/shaders/display/vr/{}.vert.spv", uf::io::root, metadata.views == 2 ? "stereo" : "flat"));
			uf::stl::string fragmentShaderFilename = uf::io::resolveURI(FMT_FORMAT("{}/shaders/display/vr/{}.frag.spv", uf::io::root, metadata.views == 2 ? "stereo" : "flat"));

			blitter.material.attachShader(vertexShaderFilename, ext::vulkan::enums::Shader::VERTEX, "vr");
			blitter.material.attachShader(fragmentShaderFilename, ext::vulkan::enums::Shader::FRAGMENT, "vr");

			{
				auto& shader = blitter.material.getShader("fragment", "vr");
				shader.aliasAttachment("color", this);
			}

			{
				pod::Transform<> transform = {};
				transform.position = {0, 0, -3};
				transform.scale = { 1, -1, 1 };
				transform.orientation = {0, 0, 0, 1};
				metadata.camera.setTransform(transform);
				metadata.camera.setProjection( ext::vulkan::clipped( ext::openvr::hmdProjectionMatrix(0, 0.001f, 0.0f) ), 0 );
				metadata.camera.setProjection( ext::vulkan::clipped( ext::openvr::hmdProjectionMatrix(1, 0.001f, 0.0f) ), 1 );
			}
		}
	#endif
	}

	this->build(true);
}

void ext::vulkan::RenderTargetRenderMode::build( bool resized ) {
	ext::vulkan::RenderMode::build();

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );
	
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( scene );

	// (re)initialize pipelines
	if ( blitter.process ) {
		blitter.descriptor.bind.width = width;
		blitter.descriptor.bind.height = height;

		blitter.update( blitter.descriptor );
	}
	
#if UF_USE_OPENVR
	if ( ext::openvr::enabled && metadata.vr ) {
		auto descriptor = blitter.descriptor;
		descriptor.pipeline = "vr";
		descriptor.renderMode = "VR";
		descriptor.bind.point = VK_PIPELINE_BIND_POINT_GRAPHICS;
		descriptor.depth.test = false;
		descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
		blitter.update( descriptor );
	}
#endif
}

void ext::vulkan::RenderTargetRenderMode::tick() {
	ext::vulkan::RenderMode::tick();

	bool resized = this->width == 0 && this->height == 0 && (ext::vulkan::states::resized || this->resized);
	bool rebuild = resized || ext::vulkan::states::rebuild || this->rebuild;

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);

	if ( resized ) {
		this->resized = false;
		renderTarget.initialize( *renderTarget.device );
	}
	if ( rebuild && blitter.process ) {
		this->build( resized );
	}
#if UF_USE_OPENVR
	if ( ext::openvr::enabled && metadata.vr ) {
		auto& shader = blitter.material.getShader("vertex", "vr");
		metadata.camera.update();
		if ( shader.hasUniform("UBO") ) {
			shader.updateBuffer( (const void*) &metadata.camera.data().viewport, sizeof(pod::Camera::Viewports), shader.getUniformBuffer("UBO") );
		}
	}
#endif
}
void ext::vulkan::RenderTargetRenderMode::destroy() {
	ext::vulkan::RenderMode::destroy();
}

void ext::vulkan::RenderTargetRenderMode::render() {
	if ( this->commands.container().empty() ) return;

	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_BEGIN, VkCommandBuffer{}, 0, {} );

	VkSubmitInfo submitInfo = this->queue();
	VkQueue queue = device->getQueue( QueueEnum::GRAPHICS );
	{
		auto lock = device->lockQueue( queue );
		VkResult res = vkQueueSubmit( queue, 1, &submitInfo, /*VK_NULL_HANDLE*/fences[states::currentBuffer]);
		VK_CHECK_QUEUE_CHECKPOINT( queue, res );
	}
	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_END, VkCommandBuffer{}, 0, {} );

	this->executed = true;
}
void ext::vulkan::RenderTargetRenderMode::createCommandBuffers( const uf::stl::vector<ext::vulkan::Graphic*>& graphics ) {
	// destroy if exists
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);

	VkCommandBufferBeginInfo cmdBufInfo = ext::vulkan::initializers::commandBufferBeginInfo();
	cmdBufInfo.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;

	auto& scene = uf::scene::getCurrentScene();

	uf::stl::vector<VkClearValue> clearValues;
	float depthClear = uf::matrix::reverseInfiniteProjection ? 0.0f : 1.0f;
	for ( auto graphic : graphics ) {
		auto descriptor = bindGraphicDescriptor(graphic->descriptor);
		depthClear = descriptor.depth.max;
		break;
	}
	for ( auto& attachment : renderTarget.attachments ) {
		auto& clearValue = clearValues.emplace_back();
		if ( attachment.descriptor.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ) {
			clearValue.color = { { 0.0f, 0.0f, 0.0f, 0.0f } };
		} else if ( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) {
			clearValue.depthStencil = { depthClear, 0 };
		}
	}

	auto& commands = getCommands();
	for (size_t frame = 0; frame < commands.size(); ++frame) {
		auto& commandBuffer = commands[frame];
		VK_CHECK_RESULT(vkBeginCommandBuffer(commandBuffer, &cmdBufInfo));
		this->gpuTimestamp( commandBuffer, frame, true );
		device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "begin" );
		{

			VkRenderPassBeginInfo renderPassBeginInfo = {};
			renderPassBeginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
			renderPassBeginInfo.pNext = nullptr;
			renderPassBeginInfo.renderArea.offset.x = 0;
			renderPassBeginInfo.renderArea.offset.y = 0;
			renderPassBeginInfo.renderArea.extent.width = width;
			renderPassBeginInfo.renderArea.extent.height = height;
			renderPassBeginInfo.clearValueCount = clearValues.size();
			renderPassBeginInfo.pClearValues = &clearValues[0];
			renderPassBeginInfo.renderPass = renderTarget.renderPass;
			renderPassBeginInfo.framebuffer = renderTarget.framebuffers[frame];

			// Update dynamic viewport state
			VkViewport viewport = {};
			viewport.width = (float) width;
			viewport.height = (float) height;
			viewport.minDepth = (float) 0.0f;
			viewport.maxDepth = (float) 1.0f;
			
			// Update dynamic scissor state
			VkRect2D scissor = {};
			scissor.extent.width = width;
			scissor.extent.height = height;
			scissor.offset.x = 0;
			scissor.offset.y = 0;

			size_t subpasses = renderTarget.passes.size();
			size_t currentPass = 0;

			// pre-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_BEGIN, commandBuffer, frame, {
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[begin]" );
			} );

			if ( this->getName() == "Compute" ) {
				for ( auto graphic : graphics ) {
					if ( graphic->descriptor.renderMode != this->getTarget() ) continue;
					if ( graphic->descriptor.pipeline != ext::vulkan::settings::pipelines::names::rt ) continue;
					device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", graphic->descriptor.pipeline) );
					graphic->record( commandBuffer );
				}
			} else {
				for ( auto& pipeline : metadata.pipelines ) {
					if ( pipeline == metadata.pipeline ) continue;
					for ( auto graphic : graphics ) {
						if ( graphic->descriptor.renderMode != this->getTarget() ) continue;
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentPass);
						descriptor.pipeline = pipeline;
						if ( pipeline == ext::vulkan::settings::pipelines::names::culling ) {
							descriptor.bind.width = graphic->descriptor.inputs.indirect.count;
							descriptor.bind.height = 1;
							descriptor.bind.depth = 1;
							descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
							VkMemoryBarrier before = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
							before.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
							before.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
							vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr );
						} else if ( pipeline == ext::vulkan::settings::pipelines::names::rt ) {
							descriptor.bind.width = width;
							descriptor.bind.height = height;
							descriptor.bind.depth = 1;
							descriptor.bind.point = VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR;
						} else {
							UF_MSG_DEBUG_IN(Render, "Aux pipeline: {}", pipeline);
						}
						device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", pipeline) );
						graphic->record( commandBuffer, descriptor, 0, pipeline == ext::vulkan::settings::pipelines::names::culling ? MIN(renderTarget.views,6) : MIN(subpasses,6), frame );
					}
				}
				if ( std::find( metadata.pipelines.begin(), metadata.pipelines.end(), ext::vulkan::settings::pipelines::names::culling ) != metadata.pipelines.end() ) {
					VkMemoryBarrier after = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
					after.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					after.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &after, 0, nullptr, 0, nullptr );
				}

				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "renderPass[begin]" );
				vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
					vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
					vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
					for ( ; currentPass < subpasses; ++currentPass ) {
						size_t currentDraw = 0;
						for ( auto graphic : graphics ) {
							if ( graphic->descriptor.renderMode != this->getTarget() ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentPass);
							device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", currentDraw) );
							graphic->record( commandBuffer, descriptor, currentPass, currentDraw++, frame );
						}

						VK_COMMAND_BUFFER_CALLBACK( currentPass, commandBuffer, frame, {
							device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("callback[{}]", currentPass) );
						} );

						if ( currentPass + 1 < subpasses ) {
							device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "nextSubpass" );
							vkCmdNextSubpass(commandBuffer, VK_SUBPASS_CONTENTS_INLINE);
						}
					}
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "renderPass[end]" );
				vkCmdEndRenderPass(commandBuffer);
			}
			
			// post-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_END, commandBuffer, frame, {
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[end]" );
			} );

		}
		device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "end" );
		this->gpuTimestamp( commandBuffer, frame, false );
		VK_CHECK_RESULT(vkEndCommandBuffer(commandBuffer));
	}
}

#endif
