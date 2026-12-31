#if LIMEN_USE_VULKAN

#include <limen/engine/property/property.h>
#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/vulkan/rendermodes/rendertarget.h>
#include "../backend.h"
#include <limen/ext/vulkan/rendermodes/base.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/rendertarget.h>
#include <limen/utils/io/fmt.h>

namespace {
	bool acquired = false;
	bool outdated = false; // the swapchain no longer the surface's (out of date, suboptimal): made again at the window's size before a frame is drawn
}

const limen::stl::string ext::vulkan::BaseRenderMode::getType() const {
	return "Swapchain";
}


void ext::vulkan::BaseRenderMode::build( bool resized ) {
	
}

void ext::vulkan::BaseRenderMode::initialize( Device& device ) {
	this->metadata.name = "Swapchain";
	auto windowSize = device.window->getSize();
	this->width = windowSize.x;
	this->height = windowSize.y;
	renderTarget.width = this->width;
	renderTarget.height = this->height;

	ext::vulkan::RenderMode::initialize( device );
	swapchain.initialize( device );
	renderTarget.device = &device;
	renderTarget.passes.clear();
	renderTarget.attachments.clear();

	struct {
		size_t color, depth;
	} attachments = {};

	attachments.color = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */ext::vulkan::settings::formats::color,
		/*.layout = */VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */1,
	});

	attachments.depth = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */ext::vulkan::settings::formats::depth,
		/*.layout = */VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */1,
	});

	metadata.attachments["color"] = attachments.color;
	metadata.attachments["depth"] = attachments.depth;

	renderTarget.addPass(
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
		{ attachments.color }, {}, {}, attachments.depth, 0, true
	);

	renderTarget.initialize( device );

	// set sync objects
	if ( !device.surfaceless ) {
		for ( auto i = 0; i < ext::vulkan::swapchain.buffers; ++i ) {
			auto& presentCompleteSemaphore = swapchain.presentCompleteSemaphores.emplace_back();
			VkSemaphoreCreateInfo semaphoreCreateInfo = {};
			semaphoreCreateInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
			semaphoreCreateInfo.pNext = nullptr;

			VK_CHECK_RESULT(vkCreateSemaphore(device, &semaphoreCreateInfo, nullptr, &presentCompleteSemaphore));
			VK_REGISTER_HANDLE(presentCompleteSemaphore);
		}
	}
}

void ext::vulkan::BaseRenderMode::tick() {
	ext::vulkan::RenderMode::tick();

	bool resized = (this->width == 0 && this->height == 0) || ext::vulkan::states::resized || this->resized || ::outdated;
	bool rebuild = resized || ext::vulkan::states::rebuild || this->rebuild;
	
	auto windowSize = device->window->getSize();

	if ( windowSize.x == this->width && windowSize.y == this->height && !::outdated ) {
		resized = false;
	}
	if ( windowSize.x == 0 || windowSize.y == 0 ) resized = false; // (minimized: made again once it has a size)

	// rebuild rendertarget
	if ( resized ) {
		this->destroy();
		this->initialize( *this->device );
		::outdated = false;
		ext::vulkan::states::rebuild = true; // (what draws into it: a resize says it, a swapchain out of date does not)
	}

	// update blitter descriptor set
	if ( rebuild && blitter.initialized ) {
		this->build( resized );
	}
}
VkSubmitInfo ext::vulkan::BaseRenderMode::queue() {
	this->gpuCollect( states::currentBuffer );
	auto& commands = getCommands( this->mostRecentCommandPoolId );

	static VkPipelineStageFlags waitStageMask[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};

	VkSubmitInfo submitInfo = {};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.pWaitDstStageMask = waitStageMask;
	if ( device->surfaceless ) {
		submitInfo.pWaitSemaphores = nullptr;
		submitInfo.waitSemaphoreCount = 0;
	} else {
		submitInfo.pWaitSemaphores = &swapchain.presentCompleteSemaphores[states::currentBuffer];
		submitInfo.waitSemaphoreCount = 1;
	}
	// the present-wait semaphore is paired with the acquired image, so it is only reused once that image is re-acquired
	submitInfo.pSignalSemaphores = &renderCompleteSemaphores[states::imageIndex];
	submitInfo.signalSemaphoreCount = 1;
	submitInfo.pCommandBuffers = &commands[states::currentBuffer];
	submitInfo.commandBufferCount = 1;
	device->submitAfterUploads( submitInfo, this->uploads, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT ); // (as RenderMode::queue)

	return submitInfo;
}
void ext::vulkan::BaseRenderMode::render() {
	// acquire (none: no frame)
	if ( !this->_acquire() ) return;

	// record command just-in-time, as the image index isn't guaranteed
	this->_record();
	this->stale &= ~( 1u << states::currentBuffer );
	
	// dispatch
	{
		VkSubmitInfo submitInfo = this->queue();
		Device::UploadsSubmit* uploads = &this->uploads;
		device->submitFrame( QueueEnum::GRAPHICS, &submitInfo, &uploads, 1, fences[states::currentBuffer] );
	}

	if ( !device->surfaceless ) {
		{
			VkQueue queue = device->getQueue( QueueEnum::PRESENT );
			auto lock = device->lockQueue( queue );
			const VkResult result = swapchain.queuePresent( queue, states::imageIndex, renderCompleteSemaphores[states::imageIndex] );
			if ( result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR ) ::outdated = true;
			else VK_CHECK_RESULT( result );
		}
	}

	states::currentBuffer = (states::currentBuffer + 1) % ext::vulkan::swapchain.buffers;
	this->executed = true;
	::acquired = false;
}

void ext::vulkan::BaseRenderMode::destroy() {
	ext::vulkan::RenderMode::destroy();

	for ( auto& presentCompleteSemaphore : swapchain.presentCompleteSemaphores ) {
		vkDestroySemaphore( *device, presentCompleteSemaphore, nullptr);
		VK_UNREGISTER_HANDLE( presentCompleteSemaphore );
	}
	swapchain.presentCompleteSemaphores.clear();
}

ext::vulkan::GraphicDescriptor ext::vulkan::BaseRenderMode::bindGraphicDescriptor( const ext::vulkan::GraphicDescriptor& reference, size_t pass ) {
	ext::vulkan::GraphicDescriptor descriptor = ext::vulkan::RenderMode::bindGraphicDescriptor(reference, pass);
	descriptor.depth.test = false;
	descriptor.depth.write = false;
	return descriptor;
}

void ext::vulkan::BaseRenderMode::createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics ) {

}
// each frame's commands are recorded as it is drawn (_record): one recorded again waits for nothing
bool ext::vulkan::BaseRenderMode::recordsBySlot() const { return true; }

bool ext::vulkan::BaseRenderMode::_acquire() {
	if ( ::acquired ) return true;
	if ( ::outdated ) return false; // (not made again yet: minimized)
	VK_CHECK_RESULT(vkWaitForFences(*device, 1, &fences[states::currentBuffer], VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT));
	if ( device->surfaceless ) {
		// no swapchain to acquire; the offscreen pool is double-buffered by currentBuffer
		states::imageIndex = states::currentBuffer;
	} else {
		// out of date (a resize the window has not said yet, a display's mode changed): no image, and no frame until it is made again; suboptimal:
		// an image, made again after
		const VkResult result = swapchain.acquireNextImage(&states::imageIndex, swapchain.presentCompleteSemaphores[states::currentBuffer]);
		if ( result == VK_ERROR_OUT_OF_DATE_KHR ) { ::outdated = true; return false; }
		if ( result == VK_SUBOPTIMAL_KHR ) ::outdated = true;
		else VK_CHECK_RESULT( result );
	}
	VK_CHECK_RESULT(vkResetFences(*device, 1, &fences[states::currentBuffer]));
	::acquired = true;
	return true;
}
void ext::vulkan::BaseRenderMode::_record() {
	auto& commands = getCommands( this->mostRecentCommandPoolId );
	auto& commandBuffer = commands[states::currentBuffer];
	vkResetCommandBuffer(commandBuffer, 0);
	{
		STATIC_THREAD_LOCAL(limen::stl::vector<ext::vulkan::Graphic*>, graphics);
	
		auto& scene = limen::scene::current(); 
		auto graph = scene.getGraph();
		for ( auto entity : graph ) {
			if ( entity->hasComponent<ext::vulkan::Graphics>() ) {
				auto& g = entity->getComponent<ext::vulkan::Graphics>();
				for ( auto& [ _, graphic ] : g ) {
					if ( !graphic.initialized || !graphic.process ) continue;
					graphics.emplace_back(&graphic);
				}
			}
		}
		ext::vulkan::drawableGraphics( graphics ); // (the graph's, the backend's)

		size_t frame = states::currentBuffer;
		auto windowSize = device->window->getSize();
		float width = windowSize.x; //this->width > 0 ? this->width : windowSize.x;
		float height = windowSize.y; //this->height > 0 ? this->height : windowSize.y;

		VkCommandBufferBeginInfo cmdBufInfo = ext::vulkan::initializers::commandBufferBeginInfo();
		cmdBufInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

		VkImageMemoryBarrier imageMemoryBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
		imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
		imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
		imageMemoryBarrier.subresourceRange.baseMipLevel = 0;
		imageMemoryBarrier.subresourceRange.levelCount = 1;
		imageMemoryBarrier.subresourceRange.baseArrayLayer = 0;
		imageMemoryBarrier.subresourceRange.layerCount = 1;
		imageMemoryBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

		limen::stl::vector<RenderMode*> layers = ext::vulkan::getRenderModes(limen::stl::vector<limen::stl::string>{"Deferred", "RenderTarget"}, false);

		float depthClear = limen::matrix::reverseInfiniteProjection ? 0.0f : 1.0f;
		for ( auto graphic : graphics ) {
			auto descriptor = bindGraphicDescriptor(graphic->descriptor);
			depthClear = descriptor.depth.max;
			break;
		}
		limen::stl::vector<VkClearValue> clearValues;
		limen::stl::vector<pod::Vector4f> clears; // none: black
		limen::property::get( scene, "system.renderer.clear values", clears );
		for ( auto& attachment : renderTarget.attachments ) {
			pod::Vector4f clearColor = clearValues.size() < clears.size() ? clears[clearValues.size()] : pod::Vector4f{0, 0, 0, 0};
			auto& clearValue = clearValues.emplace_back();
			if ( attachment.descriptor.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ) {
				clearValue.color.float32[0] = clearColor[0];
				clearValue.color.float32[1] = clearColor[1];
				clearValue.color.float32[2] = clearColor[2];
				clearValue.color.float32[3] = clearColor[3];
			} else if ( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) {
				clearValue.depthStencil = { depthClear, 0 };
			}
		}

		VkRenderPassBeginInfo renderPassBeginInfo = {};
		renderPassBeginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		renderPassBeginInfo.pNext = nullptr;
		renderPassBeginInfo.renderPass = renderTarget.renderPass;
		renderPassBeginInfo.renderArea.offset.x = 0;
		renderPassBeginInfo.renderArea.offset.y = 0;
		renderPassBeginInfo.renderArea.extent.width = width;
		renderPassBeginInfo.renderArea.extent.height = height;
		renderPassBeginInfo.clearValueCount = clearValues.size();
		renderPassBeginInfo.pClearValues = &clearValues[0];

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
		
		renderPassBeginInfo.framebuffer = renderTarget.framebuffers[states::imageIndex];

		VK_CHECK_RESULT(vkBeginCommandBuffer(commandBuffer, &cmdBufInfo));
		this->gpuTimestamp( commandBuffer, frame, true );
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "begin" );
		{
			size_t currentSubpass = 0;
			
			// pre-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_BEGIN, commandBuffer, frame, {
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[begin]" );
			} );

			device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "renderPass[begin]" );
			vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
				vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
				vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
				// render to geometry buffers
				for ( size_t eye = 0; eye < metadata.eyes; ++eye ) {
					size_t currentPass = 0;
					size_t currentDraw = 0;

					// blit any RT's that request this subpass
					for ( auto _ : layers ) {
						RenderTargetRenderMode* layer = (RenderTargetRenderMode*) _;
						auto& blitter = layer->blitter;
						if ( !blitter.initialized || !blitter.process || blitter.descriptor.subpass != currentPass || blitter.descriptor.renderMode != this->getName() || layer->metadata.offscreen ) continue;
						ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor; // bindGraphicDescriptor(blitter.descriptor, currentSubpass);
						device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("blitter[{}: {}]", layer->getName(), layer->getType()) );
						blitter.record(commandBuffer, descriptor, 0, 0, frame);
					}
				}
			device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "renderPass[end]" );
			vkCmdEndRenderPass(commandBuffer);

			// post-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_END, commandBuffer, frame, {
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[end]" );
			} );
		}

		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "end" );
		this->gpuTimestamp( commandBuffer, frame, false );
		VK_CHECK_RESULT(vkEndCommandBuffer(commandBuffer));
	}
}

#endif