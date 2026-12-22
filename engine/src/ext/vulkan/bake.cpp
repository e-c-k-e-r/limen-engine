#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/ext/vulkan/rendermodes/rendertarget.h>
#include <limen/ext/vulkan/sharedsets.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/utils/io/fmt.h>
#include <atomic>
#include <chrono>
#include <mutex>

// lightmap bakes, in two steps. The surface pass (a render mode of the baking pipeline, graph/baking: a scene's drawables drawn where their lightmap UVs put
// them) records which face each texel of the pages is of; then the deferred render mode's bake pipeline (display/deferred/comp/bake*.comp, common/bake.slangh)
// lights them a band of a page a frame, as its shading lights its pixels, by what lights the whole world: the lights that stay, with their shadows, and paths
// where the device traces rays (for which it builds the scene's acceleration structures, whatever the renderer's `rt` is). Its images and the band are
// its own descriptor set (BAKE_SET); the result is read back a layer at a time. One goes on at a time, the frames one after another while it does
namespace {
	// what a band's dispatch reads (BakeTile, display/deferred/comp/comp.slangh)
	struct Tile {
		pod::Vector4ui tile; // its first texel, its page, its texels across
		uint32_t rows = 0, samples = 0, bounces = 0, seed = 0;
	};
	struct Bake {
		limen::renderer::SceneId scene = 0;
		limen::renderer::BakeDesc desc;
		ext::vulkan::RenderTargetRenderMode* mode = NULL; // (its surface pass)
		ext::vulkan::Texture3D faces, light;
		ext::vulkan::Buffer uniforms;
		enum Step : uint8_t { SURFACE, SHADE, DONE } step = SURFACE;
		bool drawing = false; // (its surface pass draws this frame)
		bool traces = false;
		// (the band a frame lights: from row `y` of `page`, `rows` down (eight at least, doubled or halved to the frame it aims at); how many frames have
		// lit it, and since when the last)
		uint32_t page = 0, y = 0, rows = 8, shaded = 0, frames = 0;
		std::chrono::steady_clock::time_point given;
		limen::renderer::BakeId id = 0;
	};
	std::mutex bakesMutex;
	limen::stl::vector<Bake*> bakes( 1, NULL ); // [0]: none
	struct Retired { Bake* bake = NULL; uint8_t ticks = 1; };
	limen::stl::vector<Retired> retired;
	bool immediate = false, waits = false; // (what the command buffers were before a bake switched them to immediate, and that it did)
	std::atomic<bool> rays = false; // (a bake that traces is going on)
	// BAKE_SET: its layout and the one set of it, created with the first bake, written for each
	VkDescriptorSetLayout layout = VK_NULL_HANDLE;
	VkDescriptorSet set = VK_NULL_HANDLE;

	Bake* bakeOf( limen::renderer::BakeId id ) { return id && id < ::bakes.size() ? ::bakes[id] : NULL; }
	// the one going on: the first not done (the lock is the caller's)
	Bake* going( limen::renderer::SceneId scene = 0 ) {
		for ( auto* bake : ::bakes ) if ( bake && bake->step != Bake::DONE && ( !scene || bake->scene == scene ) ) return bake;
		return NULL;
	}
	void release( Bake* bake, bool deferred ) {
		if ( bake->mode ) ext::vulkan::removeRenderMode( bake->mode, true );
		bake->faces.destroy( deferred );
		bake->light.destroy( deferred );
		bake->uniforms.destroy( deferred );
		delete bake;
	}
	void writeTile( Bake& bake ) {
		Tile tile;
		tile.tile = { 0, bake.y, bake.page, bake.desc.size.x };
		tile.rows = bake.rows;
		tile.samples = bake.desc.samples;
		tile.bounces = bake.desc.bounces;
		tile.seed = bake.id * 0x9E3779B9u + bake.page * bake.desc.size.y + bake.y;
		// (written now, by a command waited on: the frame that shades it is the next, and a staged write may come frames later)
		auto commandBuffer = ext::vulkan::device.fetchCommandBuffer( ext::vulkan::QueueEnum::GRAPHICS, true );
		vkCmdUpdateBuffer( commandBuffer.handle, bake.uniforms.buffer, 0, sizeof( tile ), (const void*) &tile );
		ext::vulkan::device.flushCommandBuffer( commandBuffer );
	}
	// the set for a bake: its layout once, and its images and tile written into the one set (nothing in flight reads it: the frames are waited on)
	void writeSet( Bake& bake ) {
		auto& device = ext::vulkan::device;
		if ( ::layout == VK_NULL_HANDLE ) {
			const VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
			const limen::stl::vector<VkDescriptorSetLayoutBinding> bindings = {
				ext::vulkan::initializers::descriptorSetLayoutBinding( VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, stages, 0, 1 ),
				ext::vulkan::initializers::descriptorSetLayoutBinding( VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, stages, 1, 1 ),
				ext::vulkan::initializers::descriptorSetLayoutBinding( VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, stages, 2, 1 ),
			};
			const limen::stl::vector<VkDescriptorBindingFlags> flags( bindings.size(), 0 );
			::layout = device.descriptorLayouts.get( device.descriptorAllocator, bindings, flags, false );
			LIMEN_ASSERT( device.descriptorAllocator.allocate( &::set, ::layout ) );
		}
		vkDeviceWaitIdle( device );
		VkDescriptorImageInfo faces = bake.faces.descriptor, light = bake.light.descriptor;
		faces.imageLayout = light.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		VkDescriptorBufferInfo uniforms = bake.uniforms.descriptor;
		const VkWriteDescriptorSet writes[] = {
			ext::vulkan::initializers::writeDescriptorSet( ::set, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 0, &faces, 1 ),
			ext::vulkan::initializers::writeDescriptorSet( ::set, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, &light, 1 ),
			ext::vulkan::initializers::writeDescriptorSet( ::set, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2, &uniforms, 1 ),
		};
		vkUpdateDescriptorSets( device, 3, writes, 0, nullptr );
	}
}

bool ext::vulkan::canTrace() {
	const auto& enabled = ext::vulkan::device.extensions.enabled.device;
	const auto on = [&]( const char* name ) { auto it = enabled.find( name ); return it != enabled.end() && it->second; };
	return on( VK_KHR_RAY_QUERY_EXTENSION_NAME ) && on( VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME );
}
bool ext::vulkan::tracing() {
	return ext::vulkan::settings::pipelines::rt || ::rays.load();
}
VkDescriptorSetLayout ext::vulkan::bakeSetLayout() { return ::layout; }
VkDescriptorSet ext::vulkan::bakeSet() { return ::set; }

limen::renderer::BakeId ext::vulkan::bake( limen::renderer::SceneId scene, const limen::renderer::BakeDesc& desc ) {
	if ( !ext::vulkan::sceneLive( scene ) || desc.size.x == 0 || desc.size.y == 0 ) return 0;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		if ( ::going() ) { LIMEN_MSG_WARNING( "lightmap bake: another is going on" ); return 0; }
	}
	auto* bake = new Bake();
	bake->scene = scene;
	bake->desc = desc;
	bake->desc.layers = std::max<uint32_t>( desc.layers, 1 );
	bake->traces = desc.rays && ext::vulkan::canTrace();

	// (what no face drew is nothing: a face of 0, a light of alpha 0)
	bake->faces.mips = 0;
	bake->faces.fromBuffers( NULL, 0, VK_FORMAT_R32G32_UINT, desc.size.x, desc.size.y, bake->desc.layers, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_LAYOUT_GENERAL );
	bake->light.mips = 0;
	bake->light.fromBuffers( NULL, 0, limen::renderer::enums::Format::R8G8B8A8_UNORM, desc.size.x, desc.size.y, bake->desc.layers, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_LAYOUT_GENERAL );
	{
		auto commandBuffer = ext::vulkan::device.fetchCommandBuffer( ext::vulkan::QueueEnum::GRAPHICS, true );
		const VkClearColorValue nothing = {};
		const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		vkCmdClearColorImage( commandBuffer.handle, bake->faces.image, VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &range );
		vkCmdClearColorImage( commandBuffer.handle, bake->light.image, VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &range );
		ext::vulkan::device.flushCommandBuffer( commandBuffer );
	}
	const Tile none{};
	bake->uniforms.initialize( (const void*) &none, sizeof( none ), ext::vulkan::enums::Buffer::UNIFORM );
	::writeSet( *bake );

	// its surface pass
	auto* mode = new ext::vulkan::RenderTargetRenderMode(); // (value-initialized, as the component it was)
	mode->execute = false;
	mode->metadata.type = "depth";
	mode->metadata.pipeline = "baking";
	mode->metadata.samples = 1;
	mode->metadata.descriptor.cull = ext::vulkan::enums::CullMode::NONE;
	mode->metadata.descriptor.conservative = true; // a texel a face touches is that face's: a chart's edge texels are its own
	mode->width = desc.size.x;
	mode->height = desc.size.y;
	mode->blitter.process = false;
	bake->mode = mode;

	limen::renderer::BakeId id;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		id = (limen::renderer::BakeId) ::bakes.size();
		bake->id = id;
		::bakes.emplace_back( bake );
	}
	const auto name = FMT_FORMAT( "B:{}", id );
	mode->metadata.name = name;
	ext::vulkan::rebindDrawables( scene );
	if ( ext::vulkan::settings::experimental::registerRenderMode ) ext::vulkan::addRenderMode( mode, name );
	ext::vulkan::states::rebuild = true;
	return id;
}
uint32_t ext::vulkan::baked( limen::renderer::BakeId id ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	auto* bake = ::bakeOf( id );
	return bake && bake->step == Bake::DONE ? 1 : 0;
}
pod::Image ext::vulkan::bakedLayer( limen::renderer::BakeId id, uint32_t layer ) {
	Bake* bake = NULL;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		bake = ::bakeOf( id );
	}
	if ( !bake || layer >= bake->desc.layers ) return {};
	vkDeviceWaitIdle( ext::vulkan::device );
	return bake->light.screenshot( layer );
}
void ext::vulkan::destroyBake( limen::renderer::BakeId id ) {
	limen::stl::string name;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		auto* bake = ::bakeOf( id );
		if ( !bake ) return;
		if ( bake->step != Bake::DONE ) { bake->step = Bake::DONE; ext::vulkan::states::rebuild = true; } // (given back before it was done: its bands are not shaded on)
		ext::vulkan::unregisterRenderMode( bake->mode ); // (not drawn from now: destroyed a tick on)
		name = bake->mode->metadata.name;
		::retired.emplace_back( Retired{ bake } );
		::bakes[id] = NULL;
		::rays = false;
	}
	ext::vulkan::releaseRenderModeDrawables( name ); // (its drawables' pipelines and sets for its pass go with it; outside the bakes' lock, which binding takes inside the drawables')
}
ext::vulkan::BakeShading ext::vulkan::bakeShading( limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	auto* bake = ::going( scene );
	if ( !bake || bake->step != Bake::SHADE ) return {};
	return { bake->desc.size.x, bake->rows, bake->traces };
}
void ext::vulkan::bakeShaded( limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	auto* bake = ::going( scene );
	if ( bake && bake->step == Bake::SHADE ) ++bake->shaded;
}
// each tick, before anything is recorded: the bake going on moves along (its surface pass is created, then drawn a frame; then its bands are shaded one a frame,
// each after the frame that shaded the one before was submitted and is done); the ones given back a tick ago are destroyed; at the end, every one
void ext::vulkan::tickBakes( bool all ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		::release( r.bake, !all );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( all ) {
		for ( auto*& bake : ::bakes ) if ( bake ) { ::release( bake, false ); bake = NULL; }
		::rays = false;
		return;
	}
	auto* bake = ::going();
	if ( !bake ) {
		if ( ::waits ) { ext::vulkan::settings::defaultCommandBufferImmediate = ::immediate; ::waits = false; }
		::rays = false;
		return;
	}
	vkDeviceWaitIdle( ext::vulkan::device ); // (a frame at a time while it goes on: what the last one did is done before the next is given its band)

	if ( bake->step == Bake::SURFACE ) {
		if ( !bake->mode->executed ) return; // (created first: its pipelines, the frame before it draws)
		if ( !bake->drawing ) {
			if ( !::waits ) { ::immediate = ext::vulkan::settings::defaultCommandBufferImmediate; ::waits = true; }
			ext::vulkan::settings::defaultCommandBufferImmediate = true;
			// (rays: the scene's drawables' bottom structures and the top one, built from the next frame, before its bands are shaded)
			if ( bake->traces ) {
				::rays = true;
				ext::vulkan::traceDrawables( bake->scene );
				auto& blitter = ext::vulkan::getRenderMode( "", true ).getBlitter();
				if ( blitter.accelerationStructures.tops.empty() || blitter.accelerationStructures.tops[0].handle == VK_NULL_HANDLE ) blitter.initializeTopAccelerationStructure( 16384 );
			}
			bake->drawing = true;
			bake->mode->execute = true;
			bake->mode->setTarget( "" );
			ext::vulkan::states::rebuild = true;
			LIMEN_MSG_DEBUG_IN(Render, "Bake {}: drawing the faces of {} lightmaps", bake->mode->metadata.name, bake->desc.layers);
			return;
		}
		// (drawn: its bands are shaded from the next frame)
		bake->mode->execute = false;
		bake->step = Bake::SHADE;
		bake->page = bake->y = bake->shaded = bake->frames = 0;
		bake->rows = 8;
		::writeTile( *bake );
		bake->given = std::chrono::steady_clock::now();
		ext::vulkan::states::rebuild = true;
		LIMEN_MSG_DEBUG_IN(Render, "Bake {}: shading {} pages of {}x{} texels a band at a time, aiming at {} ms a frame{}", bake->mode->metadata.name, bake->desc.layers, bake->desc.size.x, bake->desc.size.y, bake->desc.frame, bake->traces ? FMT_FORMAT( ", {} paths of {} bounces each", bake->desc.samples, bake->desc.bounces ) : limen::stl::string( " (no rays: the lights' shadow maps, and the static field where the renderer has one)" ));
		return;
	}
	if ( bake->step == Bake::SHADE ) {
		if ( bake->shaded == 0 ) return; // (not given to a frame yet: the shading's pipeline is created, the frames recorded again)
		bake->shaded = 0;
		++bake->frames;
		// (the frame that lit it took, from being given its band to now: the next band is twice as tall under half the frame it aims at, half as tall over
		// half again; the first frame makes the shading's pipeline, and is not counted)
		const auto now = std::chrono::steady_clock::now();
		const double took = std::chrono::duration<double, std::milli>( now - bake->given ).count(), aim = std::max<uint32_t>( bake->desc.frame, 1 );
		uint32_t rows = bake->rows;
		if ( bake->frames > 1 && took < aim * 0.5 && rows < bake->desc.size.y ) rows *= 2;
		else if ( bake->frames > 1 && took > aim * 1.5 && rows > 8 ) rows /= 2;
		bake->y += bake->rows;
		if ( bake->y >= bake->desc.size.y ) { bake->y = 0; ++bake->page; }
		if ( bake->page >= bake->desc.layers ) {
			bake->step = Bake::DONE;
			::rays = false;
			ext::vulkan::states::rebuild = true;
			LIMEN_MSG_DEBUG_IN(Render, "Bake {}: done in {} frames", bake->mode->metadata.name, bake->frames);
			return;
		}
		// (a band of another height is a dispatch of another size: the frames are recorded again)
		if ( rows != bake->rows ) { bake->rows = rows; ext::vulkan::states::rebuild = true; }
		::writeTile( *bake );
		bake->given = std::chrono::steady_clock::now();
	}
}
#endif
