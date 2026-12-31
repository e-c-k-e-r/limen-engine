#if LIMEN_USE_VULKAN

#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/ext/vulkan/rendermode.h>
#include <limen/utils/debug/profile.h>
#include <mutex>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/graphic.h>

#include <limen/ext/vulkan/rendertarget.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/json/json.h>

#include <limen/ext/openvr/openvr.h>

ext::vulkan::RenderMode::~RenderMode() {
	++ext::vulkan::renderModeRevision;
	this->destroy();
}
const limen::stl::string ext::vulkan::RenderMode::getType() const {
	return "";
}
const limen::stl::string ext::vulkan::RenderMode::getDisplayName() const {
	auto name = this->getName();
	return name.empty() ? this->getType() : name;
}
const limen::stl::string ext::vulkan::RenderMode::getName() const {
//	auto& metadata = *const_cast<ext::json::Value*>(&this->metadata);
//	return metadata["name"].as<limen::stl::string>();
	return metadata.name;
}
ext::vulkan::Graphic& ext::vulkan::RenderMode::getBlitter() {
	return blitter;
}
ext::vulkan::RenderTarget& ext::vulkan::RenderMode::getRenderTarget( size_t i ) {
	return renderTarget;
}
const limen::stl::string ext::vulkan::RenderMode::getTarget() const {
//	auto& metadata = *const_cast<ext::json::Value*>(&this->metadata);
//	return metadata["target"].as<limen::stl::string>();
	return metadata.target;
}
void ext::vulkan::RenderMode::setTarget( const limen::stl::string& target ) {
//	this->metadata["target"] = target;
	metadata.target = target;
}

void ext::vulkan::RenderMode::bindCallback( int32_t subpass, const ext::vulkan::RenderMode::callback_t& callback ) {
	commandBufferCallbacks[subpass] = callback;
}


bool ext::vulkan::RenderMode::hasAttachment( const limen::stl::string& name ) const {
	return metadata.attachments.count(name) > 0;
}
const ext::vulkan::RenderTarget::Attachment& ext::vulkan::RenderMode::getAttachment( const limen::stl::string& name ) const {
	LIMEN_ASSERT_MSG( hasAttachment( name ), "attachment in `{}`: {} not found: {}", this->getName(), this->getType(), name );
	return renderTarget.attachments[metadata.attachments.at(name)];
}
size_t ext::vulkan::RenderMode::getAttachmentIndex( const limen::stl::string& name ) const {
	return hasAttachment( name ) ? metadata.attachments.at(name) : SIZE_MAX;
}
bool ext::vulkan::RenderMode::hasBuffer( const limen::stl::string& name ) const {
	return metadata.buffers.count(name) > 0;
}
const ext::vulkan::Buffer& ext::vulkan::RenderMode::getBuffer( const limen::stl::string& name ) const {
	LIMEN_ASSERT_MSG( hasBuffer( name ), "attachment in `{}`: {} not found: {}", this->getName(), this->getType(), name );
	return this->buffers[metadata.buffers.at(name)];
}
size_t ext::vulkan::RenderMode::getBufferIndex( const limen::stl::string& name ) const {
	return hasBuffer( name ) ? metadata.buffers.at(name) : SIZE_MAX;
}

#include "./readback.inl" // shared with ext::vulkan::Texture::screenshot: same readback, same traps

pod::Image ext::vulkan::RenderMode::screenshot( size_t attachmentID, size_t layerID ) {
	pod::Image image;
	if ( !device || renderTarget.attachments.size() <= attachmentID ) return image;
	auto& attachment = renderTarget.attachments[attachmentID];

	// A presentable image may only be used between its acquire and its present, and this runs outside
	// the frame loop ("performs a layout transition on presentable VkImage ... not acquired"). Touching
	// it here reads nothing and wedges the GPU, so capture a scene attachment (`output`) instead.
	if ( attachment.descriptor.aliased || attachment.descriptor.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ) {
		LIMEN_MSG_WARNING("screenshot: attachment {} of `{}` is a swapchain image; capture the scene `output` attachment", attachmentID, getName());
		return image;
	}

	if ( !(attachment.descriptor.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ) {
		// RADV lets this through, the spec does not: the attachment has to be created transfer-source.
		LIMEN_MSG_WARNING("screenshot: attachment {} of `{}` was not created with TRANSFER_SRC usage; the copy is undefined behaviour", attachmentID, getName());
	}

	if ( !readback::usable(device->physicalDevice, attachment.descriptor.format) ) return image;

	// the render target's own size is 0 until it is (re)built, the attachment remembers its extent
	uint32_t width = attachment.descriptor.width ? attachment.descriptor.width : renderTarget.width;
	uint32_t height = attachment.descriptor.height ? attachment.descriptor.height : renderTarget.height;
	if ( !width || !height ) {
		LIMEN_MSG_WARNING("screenshot: attachment {} of `{}` has no extent yet ({}x{})", attachmentID, getName(), width, height);
		return image;
	}

	VkImage temporary;
	VkImageCreateInfo imageCreateInfo;
	readback::linearDst(imageCreateInfo, attachment.descriptor.format, width, height); // in-format copy, linear + GENERAL

	VmaAllocation allocation;
	VmaAllocationInfo allocationInfo;
	VmaAllocationCreateInfo allocationCreateInfo = {};
	allocationCreateInfo.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
	VkResult created = vmaCreateImage(allocator, &imageCreateInfo, &allocationCreateInfo, &temporary, &allocation, &allocationInfo);
	if ( created != VK_SUCCESS ) { // a failed screenshot must not take the engine down with it
		LIMEN_MSG_WARNING("screenshot: readback image failed to create ({}) at {}x{} format {}", (int)created, width, height, (uint32_t)attachment.descriptor.format);
		return image;
	}
	VK_REGISTER_HANDLE( temporary );
	VkDeviceMemory temporaryMemory = allocationInfo.deviceMemory;

	auto commandBuffer = device->fetchCommandBuffer(QueueEnum::GRAPHICS, true); // waits on flush
	
	// One barrier struct per image on purpose: the shared one left the attachment's transition
	// with srcAccessMask 0, so the copy read pixels the render pass had not finished writing.
	VkImageMemoryBarrier temporaryBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	temporaryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	temporaryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	temporaryBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	temporaryBarrier.subresourceRange.baseMipLevel = 0;
	temporaryBarrier.subresourceRange.levelCount = 1;
	temporaryBarrier.subresourceRange.baseArrayLayer = 0;
	temporaryBarrier.subresourceRange.layerCount = 1;
	temporaryBarrier.image = temporary;
	temporaryBarrier.srcAccessMask = 0;
	temporaryBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	temporaryBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	temporaryBarrier.newLayout = VK_IMAGE_LAYOUT_GENERAL; // GENERAL is the only layout a linear image may sit in
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &temporaryBarrier );

	VkImageMemoryBarrier attachmentBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	attachmentBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	attachmentBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	attachmentBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	attachmentBarrier.subresourceRange.baseMipLevel = 0;
	attachmentBarrier.subresourceRange.levelCount = 1;
	attachmentBarrier.subresourceRange.baseArrayLayer = layerID;
	attachmentBarrier.subresourceRange.layerCount = 1;
	attachmentBarrier.image = attachment.image;
	attachmentBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	attachmentBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	// layout between frames is the one it is read in, not written in (Texture::remapRenderpassLayout)
	const VkImageLayout resting = ext::vulkan::Texture::remapRenderpassLayout( attachment.descriptor.layout );
	attachmentBarrier.oldLayout = resting;
	attachmentBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &attachmentBarrier );

	if ( attachment.descriptor.samples > 1 ) {
		VkOffset3D blitSize;
		blitSize.x = renderTarget.width;
		blitSize.y = renderTarget.height;
		blitSize.z = 1;

		VkImageResolve imageResolveRegion{};
		imageResolveRegion.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		imageResolveRegion.srcSubresource.baseArrayLayer = layerID;
		imageResolveRegion.srcSubresource.layerCount = 1;
	//	imageResolveRegion.srcOffsets[1] = blitSize;
		imageResolveRegion.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		imageResolveRegion.dstSubresource.baseArrayLayer = 0;
		imageResolveRegion.dstSubresource.layerCount = 1;
	//	imageResolveRegion.dstOffsets[1] = blitSize;
		imageResolveRegion.extent = { width, height, 1 };

		vkCmdResolveImage(  commandBuffer, attachment.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, temporary, VK_IMAGE_LAYOUT_GENERAL, 1, &imageResolveRegion );
	} else { // same format on both sides, so a copy is legal and a scale is not wanted
		VkImageCopy imageCopy{};
		imageCopy.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		imageCopy.srcSubresource.baseArrayLayer = layerID;
		imageCopy.srcSubresource.layerCount = 1;
		imageCopy.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		imageCopy.dstSubresource.baseArrayLayer = 0;
		imageCopy.dstSubresource.layerCount = 1;
		imageCopy.extent = { width, height, 1 };

		vkCmdCopyImage( commandBuffer, attachment.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, temporary, VK_IMAGE_LAYOUT_GENERAL, 1, &imageCopy );
	}
	temporaryBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	temporaryBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	temporaryBarrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
	temporaryBarrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 0, NULL, 1, &temporaryBarrier );

	attachmentBarrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	attachmentBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	attachmentBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	attachmentBarrier.newLayout = resting;
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &attachmentBarrier );

	// This runs on the io thread, outside the frame loop, and the scene attachment is written by more
	// than one queue (VXGI binds it as storage), so a plain submit races the work in flight and the
	// amdgpu scheduler resets the ring. Every submitter here holds exactly one per-queue lock, so
	// taking them in this fixed order cannot invert; holding them all (families collapse to one mutex
	// where they share a queue) keeps the compute queue from writing the attachment mid-copy.
	{
		VkQueue queue = device->getQueue( QueueEnum::GRAPHICS );
		limen::stl::vector<VkQueue> locked;
		limen::stl::vector<std::unique_lock<std::mutex>> guards;
		for ( auto family : { QueueEnum::GRAPHICS, QueueEnum::PRESENT, QueueEnum::COMPUTE, QueueEnum::TRANSFER, QueueEnum::ACQUIRE } ) {
			VkQueue other = device->getQueue( family );
			if ( !other || std::find( locked.begin(), locked.end(), other ) != locked.end() ) continue;
			locked.emplace_back( other );
			guards.emplace_back( device->lockQueue( other ) );
		}
		vkDeviceWaitIdle( *device );
		VK_CHECK_RESULT( vkEndCommandBuffer( commandBuffer.handle ) );
		VkFence fence = device->getFence();
		VkSubmitInfo submitInfo = ext::vulkan::initializers::submitInfo();
		submitInfo.commandBufferCount = 1;
		submitInfo.pCommandBuffers = &commandBuffer.handle;
		VK_CHECK_RESULT( vkQueueSubmit( queue, 1, &submitInfo, fence ) );
		VK_CHECK_RESULT( vkWaitForFences( *device, 1, &fence, VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT ) );
		device->destroyFence( fence );
		device->reusable.commandBuffers[QueueEnum::GRAPHICS][limen::thread::current_id()].emplace( commandBuffer.handle );
	}

	const uint8_t* data;
	vmaMapMemory( allocator, allocation, (void**)&data );
	image = readback::toImage( device->logicalDevice, temporary, data, attachment.descriptor.format, width, height );
	vmaUnmapMemory( allocator, allocation );
	vmaDestroyImage(allocator, temporary, allocation);
	VK_UNREGISTER_HANDLE( temporary );
	return image;
}

ext::vulkan::GraphicDescriptor ext::vulkan::RenderMode::bindGraphicDescriptor( const ext::vulkan::GraphicDescriptor& reference, size_t pass ) {
	ext::vulkan::GraphicDescriptor descriptor = reference;
	descriptor.subpass = pass;
	descriptor.pipeline = metadata.pipeline;
	descriptor.bind.width = this->width ? this->width : settings::width;
	descriptor.bind.height = this->height ? this->height : settings::height;
	descriptor.bind.depth = metadata.eyes;
	descriptor.bind.point = VK_PIPELINE_BIND_POINT_GRAPHICS;
	if ( limen::matrix::reverseInfiniteProjection ) {
		descriptor.depth.operation = ext::vulkan::enums::Compare::GREATER_OR_EQUAL;
		descriptor.depth.min = 1.0f;
		descriptor.depth.max = 0.0f;
	} else {
		descriptor.depth.operation = ext::vulkan::enums::Compare::LESS;
		descriptor.depth.min = 0.0f;
		descriptor.depth.max = 1.0f;
	}

	const auto& over = metadata.descriptor;
	if ( over.cull >= 0 ) descriptor.cullMode = (ext::vulkan::enums::CullMode::type_t) over.cull;
	if ( over.conservative ) descriptor.conservative = true;
	if ( over.bias.enabled ) {
		descriptor.depth.bias.enable = VK_TRUE;
		descriptor.depth.bias.constant = over.bias.constant;
		descriptor.depth.bias.slope = over.bias.slope;
		descriptor.depth.bias.clamp = over.bias.clamp;
	}

//	descriptor.renderMode = this->getName();
	// invalidate
	if ( /*metadata.target != "" &&*/ descriptor.renderMode != this->getName() && descriptor.renderMode != metadata.target ) {
		descriptor.invalidated = true;
	} else {
		descriptor.renderMode = this->getName();
	}
	return descriptor;
}

void ext::vulkan::RenderMode::createCommandBuffers() {
	STATIC_THREAD_LOCAL(limen::stl::vector<ext::vulkan::Graphic*>, graphics);
	
	ext::vulkan::immediateGraphics( graphics ); // (the world text's and the debug's, the backend's)
	ext::vulkan::drawableGraphics( graphics ); // (the graph's, the backend's)
	for ( auto* graphic : overlays ) if ( graphic->initialized && graphic->process ) graphics.emplace_back( graphic );

//	this->synchronize();
//	bindPipelines( graphics );

	//lockMutex();
	createCommandBuffers( graphics );
	//unlockMutex();

	this->mostRecentCommandPoolId = limen::thread::current_id();
	this->rebuild = false;
	this->rerecord = false;
	this->stale = 0;
	this->execute = true;
}
// one slot recorded again into the commands the last recording made (their thread's pool held): its fence waited, it is not in use
void ext::vulkan::RenderMode::recordSlot( size_t slot ) {
	STATIC_THREAD_LOCAL(limen::stl::vector<ext::vulkan::Graphic*>, graphics);
	ext::vulkan::immediateGraphics( graphics );
	ext::vulkan::drawableGraphics( graphics );
	for ( auto* graphic : overlays ) if ( graphic->initialized && graphic->process ) graphics.emplace_back( graphic );
	auto pool = device->getCommandPool( this->queueEnum, this->mostRecentCommandPoolId );
	auto lock = device->lockPool( pool );
	this->onlySlot = (int32_t) slot;
	createCommandBuffers( graphics );
	this->onlySlot = -1;
	this->stale &= ~( 1u << slot );
}
ext::vulkan::RenderMode::commands_container_t& ext::vulkan::RenderMode::getCommands( limen::thread::id_t id ) {
	bool exists = this->commands.has(id); //this->commands.count(id) > 0;
	auto& commands = this->commands.get(id); //this->commands[id];
	if ( !exists ) {
		commands.resize( swapchain.buffers );

		auto pool = device->getCommandPool(this->queueEnum, id);
		{
			auto lock = device->lockPool( pool );
			VkCommandBufferAllocateInfo cmdBufAllocateInfo = ext::vulkan::initializers::commandBufferAllocateInfo(
				pool,
				VK_COMMAND_BUFFER_LEVEL_PRIMARY,
				static_cast<uint32_t>(commands.size())
			);

			VK_CHECK_RESULT(vkAllocateCommandBuffers(*device, &cmdBufAllocateInfo, commands.data()));
		}
	}
	return commands;
}
void ext::vulkan::RenderMode::lockMutex( limen::thread::id_t id ) {
	this->commands.lockMutex( id );
}
bool ext::vulkan::RenderMode::tryMutex( limen::thread::id_t id ) {
	return this->commands.tryMutex( id );
}
void ext::vulkan::RenderMode::unlockMutex( limen::thread::id_t id ) {
	this->commands.unlockMutex( id );
}
std::lock_guard<std::mutex> ext::vulkan::RenderMode::guardMutex( limen::thread::id_t id ) {
	return this->commands.guardMutex( id );
}
void ext::vulkan::RenderMode::cleanupAllCommands() {
	auto& container = this->commands.container();
	for ( auto& [ threadID , commandBuffers ] : container ) {
		if ( commandBuffers.empty() ) continue;

		VkQueue queue = device->getQueue( queueEnum, threadID );
		{
			auto lock = device->lockQueue( queue );
			vkQueueWaitIdle( queue );
		}
	/*
		VkResult res = vkWaitForFences( *device, fences.size(), fences.data(), VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT );
		VK_CHECK_QUEUE_CHECKPOINT( queue, res );
	*/
		
		for ( auto& commandBuffer : commandBuffers ) {
			device->releaseCheckpoint( commandBuffer );
		}

		{
			auto pool = device->getCommandPool(queueEnum, threadID);
			auto lock = device->lockPool( pool );
			vkFreeCommandBuffers( *device, pool, static_cast<uint32_t>(commandBuffers.size()), commandBuffers.data());
		}
		commandBuffers.clear();
	}
	container.clear();
	this->stale = 0;
}
void ext::vulkan::RenderMode::cleanupCommands( limen::thread::id_t id ) {
	auto& container = this->commands.container();
	for ( auto& [ threadID, commandBuffers ] : container ) {
		if ( threadID == id ) continue;
		if ( commandBuffers.empty() ) continue;
		

		VkQueue queue = device->getQueue( queueEnum, threadID );
		{
			auto lock = device->lockQueue( queue );
			vkQueueWaitIdle( queue );
		}
	/*
		VkResult res = vkWaitForFences( *device, fences.size(), fences.data(), VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT );
		VK_CHECK_QUEUE_CHECKPOINT( queue, res );
	*/

		for ( auto& commandBuffer : commandBuffers ) {
			device->releaseCheckpoint( commandBuffer );
		}

		{
			auto pool = device->getCommandPool(queueEnum, threadID);
			auto lock = device->lockPool( pool );
			vkFreeCommandBuffers( *device, pool, static_cast<uint32_t>(commandBuffers.size()), commandBuffers.data());
		}
		commandBuffers.clear();
	}
	this->commands.cleanup( id );
}
void ext::vulkan::RenderMode::createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics ) {

}
void ext::vulkan::RenderMode::bindPipelines() {
	limen::stl::vector<ext::vulkan::Graphic*> graphics;
	ext::vulkan::drawableGraphics( graphics );
	//this->synchronize();
	this->bindPipelines( graphics );
	this->execute = true;
}
void ext::vulkan::RenderMode::bindPipelines( const limen::stl::vector<ext::vulkan::Graphic*>& graphics ) {
	//lockMutex();
	for ( auto* pointer : graphics ) {
		auto& graphic = *pointer;
		for ( size_t currentPass = 0; currentPass < renderTarget.passes.size(); ++currentPass ) {
			auto& subpass = renderTarget.passes[currentPass];
			if ( !subpass.autoBuildPipeline ) continue;

			// bind to this render mode
			for ( auto& pipeline : metadata.pipelines ) {
				ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic.descriptor, currentPass);
				descriptor.pipeline = pipeline;
				// pipelines push constants by the bind point they were created for
				if ( pipeline == settings::pipelines::names::culling || pipeline == "skinning" || pipeline == "particles" ) descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				// ignore invalidated descriptors
				if ( descriptor.invalidated ) continue;
				// ignore if pipeline exists for this render mode
				if ( graphic.hasPipeline( descriptor ) ) continue;
				// if pipeline name is specified for the rendermode, check if we have shaders for it
				size_t shaders = 0;
				for ( auto& shader : graphic.material.shaders ) if ( shader.metadata.pipeline == descriptor.pipeline ) ++shaders;
				if ( shaders == 0 ) continue;
				graphic.update( descriptor );
			}
		}
	}
	//unlockMutex();
}
namespace {
	constexpr size_t gpuQueryFrames = 16;
	constexpr size_t gpuQuerySlots = 16; // per frame: the begin, the marks, the end
	std::mutex gpuQueryMutex;
}
void ext::vulkan::RenderMode::gpuTimestamp( VkCommandBuffer commandBuffer, size_t frame, bool begin ) {
	if ( frame >= gpuQueryFrames || !device || device->properties.limits.timestampPeriod <= 0 ) return;
	if ( !gpuQueryPool ) {
		std::lock_guard<std::mutex> lock( gpuQueryMutex );
		if ( !gpuQueryPool ) {
			VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
			info.queryType = VK_QUERY_TYPE_TIMESTAMP;
			info.queryCount = gpuQueryFrames * gpuQuerySlots;
			VkQueryPool pool = VK_NULL_HANDLE;
			if ( vkCreateQueryPool( *device, &info, nullptr, &pool ) != VK_SUCCESS ) return;
			gpuQueryPool = pool;
		}
	}
	if ( begin ) {
		vkCmdResetQueryPool( commandBuffer, gpuQueryPool, frame * gpuQuerySlots, gpuQuerySlots );
		vkCmdWriteTimestamp( commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, gpuQueryPool, frame * gpuQuerySlots );
		gpuMarkLabels[frame][0] = nullptr;
		gpuMarkCount[frame] = 1;
	} else {
		// the end is a mark with no label (it closes the last section, and the whole)
		gpuMark( commandBuffer, frame, nullptr );
	}
}
void ext::vulkan::RenderMode::gpuMark( VkCommandBuffer commandBuffer, size_t frame, const char* label ) {
	if ( frame >= gpuQueryFrames || !gpuQueryPool || gpuMarkCount[frame] == 0 ) return;
	const size_t slot = gpuMarkCount[frame];
	// the last slot is kept for the end
	if ( slot >= gpuQuerySlots || ( label && slot + 1 >= gpuQuerySlots ) ) return;
	vkCmdWriteTimestamp( commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, gpuQueryPool, frame * gpuQuerySlots + slot );
	gpuMarkLabels[frame][slot] = label;
	gpuMarkCount[frame] = slot + 1;
}
void ext::vulkan::RenderMode::gpuCollect( size_t frame ) {
	if ( frame >= gpuQueryFrames || !gpuQueryPool ) return;
	uint32_t bit = 1u << frame;
	bool pending = gpuQueryPending & bit;
	gpuQueryPending |= bit;
	if ( pending && limen::profile::enabled ) {
		uint64_t ticks[gpuQuerySlots] = {};
		const size_t count = gpuMarkCount[frame];
		// no WAIT flag: a set that hasn't landed is simply skipped
		if ( count >= 2 && vkGetQueryPoolResults( *device, gpuQueryPool, frame * gpuQuerySlots, count, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT ) == VK_SUCCESS && ticks[count - 1] >= ticks[0] ) {
			const double toMs = (double) device->properties.limits.timestampPeriod / 1e6;
			const limen::stl::string name = this->getDisplayName();
			limen::profile::gpu( limen::profile::intern( "gpu: " + name ), ( ticks[count - 1] - ticks[0] ) * toMs );
			// sections the render mode marked, the last is the end's, which is the whole when there are none
			if ( count > 2 ) for ( size_t i = 1; i < count; ++i ) {
				const char* label = gpuMarkLabels[frame][i];
				if ( !label || ticks[i] < ticks[i - 1] ) continue;
				limen::profile::gpu( limen::profile::intern( "gpu: " + name + ": " + label ), ( ticks[i] - ticks[i - 1] ) * toMs );
			}
		}
	}
}
VkSubmitInfo ext::vulkan::RenderMode::queue() {
	if ( !metadata.limiter.execute ) return {};
	this->gpuCollect( states::currentBuffer );

	auto& commands = getCommands( this->mostRecentCommandPoolId );

	VkSubmitInfo submitInfo = {};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.pWaitDstStageMask = NULL;
	submitInfo.pWaitSemaphores = NULL;
	submitInfo.waitSemaphoreCount = 0;
	submitInfo.pSignalSemaphores = NULL; // &renderCompleteSemaphores[states::currentBuffer];
	submitInfo.signalSemaphoreCount = 0; // 1;
	submitInfo.pCommandBuffers = &commands[states::currentBuffer];
	submitInfo.commandBufferCount = 1;
	// what the frame reads was copied in on the transfer queue, which may be one of its own running beside this one: it waits for them
	device->submitAfterUploads( submitInfo, this->uploads, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT );

	return submitInfo;
}

void ext::vulkan::RenderMode::initialize( Device& device ) {
	this->device = &device;

	// this->width = 0; //ext::vulkan::width;
	// this->height = 0; //ext::vulkan::height;
	if ( this->scale == 0 ) this->scale = 1;	
	{
		if ( this->width > 0 ) renderTarget.width = this->width;
		if ( this->height > 0 ) renderTarget.height = this->height;
		if ( this->scale > 0 ) renderTarget.scale = this->scale;
	}

	// set enum type
	this->queueEnum = this->getType() == "Compute" ? QueueEnum::COMPUTE : QueueEnum::GRAPHICS;

	// Set sync objects
	{
		// Fences (Used to check draw command buffer completion)
		VkFenceCreateInfo fenceCreateInfo = {};
		fenceCreateInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
		// Create in signaled state so we don't wait on first render of each command buffer
		fenceCreateInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		fences.resize( swapchain.buffers );
		for ( auto& fence : fences ) {
			VK_CHECK_RESULT(vkCreateFence(device, &fenceCreateInfo, nullptr, &fence));
			VK_REGISTER_HANDLE( fence );
		}
		// Set sync objects
		for ( auto i = 0; i < ext::vulkan::swapchain.buffers; ++i ) {
			auto& renderCompleteSemaphore = renderCompleteSemaphores.emplace_back();
			// Semaphores (Used for correct command ordering)
			VkSemaphoreCreateInfo semaphoreCreateInfo = {};
			semaphoreCreateInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
			semaphoreCreateInfo.pNext = nullptr;
			// Semaphore used to ensures that all commands submitted have been finished before submitting the image to the queue
			VK_CHECK_RESULT(vkCreateSemaphore(device, &semaphoreCreateInfo, nullptr, &renderCompleteSemaphore));
			VK_REGISTER_HANDLE( renderCompleteSemaphore );
		}
	}

	if ( std::find( metadata.pipelines.begin(), metadata.pipelines.end(), metadata.pipeline ) == metadata.pipelines.end() ) {
		metadata.pipelines.emplace_back(metadata.pipeline);
	}
/*
	if ( !this->hasBuffer("camera") ) {
		this->metadata.buffers["camera"] = this->initializeBuffer( (const void*) nullptr, sizeof(pod::Camera::Viewports), ext::vulkan::enums::Buffer::UNIFORM );
	}
*/
}

void ext::vulkan::RenderMode::build( bool resized ) {

}
void ext::vulkan::RenderMode::tick() {
	if ( ext::vulkan::states::resized || limen::renderer::states::rebuild || rebuild ) {
		synchronize();
		cleanupAllCommands();
	}
	
	if ( metadata.limiter.frequency > 0 ) {
		if ( metadata.limiter.timer > metadata.limiter.frequency ) {
			metadata.limiter.timer = 0;
			metadata.limiter.execute = true;
		} else {
			metadata.limiter.timer = metadata.limiter.timer + limen::time::delta;
			metadata.limiter.execute = false;
		}
	}
}

void ext::vulkan::RenderMode::render() {
	//this->synchronize();
}

void ext::vulkan::RenderMode::destroy() {
	if ( device ) vkDeviceWaitIdle(*device);
	this->synchronize();

	renderTarget.destroy();

	for ( auto& pair : this->commands.container() ) {
		if ( !pair.second.empty() ) {
			auto pool = device->getCommandPool(this->queueEnum, pair.first);
			auto lock = device->lockPool( pool );
			vkFreeCommandBuffers( *device, pool, static_cast<uint32_t>(pair.second.size()), pair.second.data());
		}
		pair.second.clear();
	}
	for ( auto& renderCompleteSemaphore : renderCompleteSemaphores ) {
		vkDestroySemaphore( *device, renderCompleteSemaphore, nullptr);
		VK_UNREGISTER_HANDLE( renderCompleteSemaphore );
	}

	for ( auto& fence : fences ) {
		vkDestroyFence( *device, fence, nullptr);
		VK_UNREGISTER_HANDLE( fence );
	}

	if ( gpuQueryPool ) { vkDestroyQueryPool( *device, gpuQueryPool, nullptr ); gpuQueryPool = VK_NULL_HANDLE; gpuQueryPending = 0; }
	renderCompleteSemaphores.clear();
	fences.clear();
	blitter.destroy();
	ext::vulkan::Buffers::destroy();
}
void ext::vulkan::RenderMode::synchronize( uint64_t timeout ) {
	if ( !device ) return;
	if ( fences.empty() ) return;
	lockMutex();
	
	VkQueue queue = device->getQueue( queueEnum, this->mostRecentCommandPoolId );
	{
		auto lock = device->lockQueue( queue );
		VkResult res = vkWaitForFences( *device, fences.size(), fences.data(), VK_TRUE, timeout );
	//	VkResult res = vkWaitForFences(*device, 1, &fences[states::currentBuffer], VK_TRUE, timeout);
		VK_CHECK_QUEUE_CHECKPOINT( queue, res );
	}

	unlockMutex();
}
void ext::vulkan::RenderMode::pipelineBarrier( VkCommandBuffer commandBuffer, uint8_t state ) {
	VkImageMemoryBarrier imageMemoryBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.subresourceRange.baseMipLevel = 0;
	imageMemoryBarrier.subresourceRange.levelCount = 1;
	imageMemoryBarrier.subresourceRange.baseArrayLayer = 0;
	imageMemoryBarrier.subresourceRange.layerCount = 1;
	imageMemoryBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

	for ( auto& attachment : renderTarget.attachments ) {
		if ( !(attachment.descriptor.usage & VK_IMAGE_USAGE_SAMPLED_BIT) ) continue;
		if (  (attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) ) continue;
		
		VkPipelineStageFlags srcStageMask, dstStageMask;
		imageMemoryBarrier.image = attachment.image;
		imageMemoryBarrier.oldLayout = attachment.descriptor.layout;
		imageMemoryBarrier.newLayout = attachment.descriptor.layout;
	
		switch ( state ) {
			case 0: {
				imageMemoryBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
				imageMemoryBarrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
				imageMemoryBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
				dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
			} break;
			case 1: {
				imageMemoryBarrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
				imageMemoryBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
				imageMemoryBarrier.newLayout = attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
				srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
				dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			} break;
			// ensure 
			default: {
				imageMemoryBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				imageMemoryBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
				srcStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
				dstStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
			}
		}
		
		vkCmdPipelineBarrier( commandBuffer,
			srcStageMask, dstStageMask,
			VK_FLAGS_NONE,
			0, NULL,
			0, NULL,
			1, &imageMemoryBarrier
		);

		attachment.descriptor.layout = imageMemoryBarrier.newLayout;
	}
}

#endif