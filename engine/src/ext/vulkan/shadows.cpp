#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/ext/vulkan/rendermodes/rendertarget.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/io/fmt.h>
#include <mutex>

// lights' shadow maps: a depth render mode each, a view's while the scene gives its light (setShadows, each frame), drawn when it is due and read through the light's entries in the light buffer,
// at the places in the view's texture table it answers (after the scene's images)
namespace {
	struct Caster {
		limen::renderer::ViewId view = 0;
		uint64_t owner = 0;
		ext::vulkan::RenderTargetRenderMode* mode = NULL;
		pod::Camera::Viewports viewports = {}; // what it is drawn from (written to its camera when it is drawn)
		pod::Vector2ui size = {};
		size_t views = 0;
		bool pending = false; // asked for and not drawn yet
		bool drawn = false; // drawn at all: what it holds is the light's
		uint64_t given = 0; // the setShadows it was last given in
	};
	std::mutex castersMutex;
	limen::stl::vector<Caster> casters;
	limen::stl::unordered_set<const ext::vulkan::RenderMode*> modes; // (the render loop asks)
	// a view's maps that are read this frame, in the order of their places in its table
	struct Maps { limen::stl::vector<ext::vulkan::Texture2D> flat; limen::stl::vector<ext::vulkan::TextureCube> cube; };
	limen::stl::unordered_map<limen::renderer::ViewId, Maps> maps;
	// let go of: no longer registered at once, destroyed a tick on (the frames in flight done with it)
	struct Retired { ext::vulkan::RenderTargetRenderMode* mode = NULL; uint8_t ticks = 1; };
	limen::stl::vector<Retired> retired;

	void retire( Caster& caster ) {
		if ( !caster.mode ) return;
		::modes.erase( caster.mode );
		ext::vulkan::unregisterRenderMode( caster.mode );
		::retired.emplace_back( Retired{ caster.mode } );
		caster.mode = NULL;
	}
	ext::vulkan::RenderTargetRenderMode* make( const limen::renderer::Shadow& shadow ) {
		auto* mode = new ext::vulkan::RenderTargetRenderMode(); // (value-initialized, as the component it was)
		auto& renderMode = *mode;
		renderMode.metadata.type = "depth";
		renderMode.metadata.pipeline = "depth";
		if ( ext::vulkan::settings::pipelines::culling ) renderMode.metadata.pipelines.emplace_back( "culling" );
		auto& bias = renderMode.metadata.descriptor.bias;
		bias.enabled = true;
		bias.constant = shadow.bias.constant;
		bias.slope = shadow.bias.slope;
		bias.clamp = shadow.bias.clamp;
		renderMode.metadata.views = shadow.views.size();
		renderMode.blitter.process = false;
		renderMode.execute = false;
		renderMode.width = shadow.size.x;
		renderMode.height = shadow.size.y;
		const auto name = FMT_FORMAT( "RT:{}", shadow.owner );
		renderMode.metadata.name = name;
		if ( ext::vulkan::settings::experimental::registerRenderMode ) ext::vulkan::addRenderMode( mode, name );
		ext::vulkan::states::rebuild = true;
		::modes.emplace( mode );
		return mode;
	}
}

bool ext::vulkan::isShadowCaster( const ext::vulkan::RenderMode* mode ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	return ::modes.count( mode ) > 0;
}
// every shadow the view keeps, each frame: where each is read answered in its `map`
void ext::vulkan::setShadows( limen::renderer::ViewId view, limen::stl::vector<limen::renderer::Shadow>& shadows ) {
	constexpr uint32_t MODE_SPLIT = 0, MODE_CUBEMAP = 1, MODE_SEPARATE_2DS = 2;
	// (the maps come after the images of the view's scene in its table)
	uint32_t flatOffset = 0, cubeOffset = 0;
	ext::vulkan::viewImageCounts( view, flatOffset, cubeOffset );
	std::lock_guard<std::mutex> lock( ::castersMutex );
	static uint64_t calls = 0;
	const uint64_t call = ++calls;
	auto& read = ::maps[view];
	read.flat.clear();
	read.cube.clear();

	for ( auto& shadow : shadows ) {
		Caster* caster = NULL;
		for ( auto& c : ::casters ) if ( c.view == view && c.owner == shadow.owner && c.mode ) { caster = &c; break; }
		if ( caster && ( caster->size != shadow.size || caster->views != shadow.views.size() ) ) ::retire( *caster ); // (recreated for what it is now)
		if ( !caster || !caster->mode ) {
			if ( !caster ) {
				for ( auto& c : ::casters ) if ( !c.mode ) { caster = &c; break; }
				if ( !caster ) caster = &::casters.emplace_back();
			}
			*caster = Caster{ .view = view, .owner = shadow.owner, .mode = ::make( shadow ), .size = shadow.size, .views = shadow.views.size() };
		}
		auto& mode = *caster->mode;
		caster->given = call;
		// what was asked for the frame before was drawn when it ran
		if ( caster->pending && mode.executed ) { caster->pending = false; caster->drawn = true; }
		if ( shadow.due ) caster->pending = true;
		mode.execute = mode.metadata.limiter.execute = caster->pending;
		if ( caster->pending ) mode.executed = false;
		for ( size_t i = 0; i < shadow.views.size() && i < limen::camera::maxViews; ++i ) caster->viewports.matrices[i] = { shadow.views[i].view, ext::vulkan::clipped( shadow.views[i].projection ) };

		shadow.map = -1;
		if ( shadow.count == 0 ) continue; // (not read)
		// a map that has not been drawn, and is not about to be (its pass comes before the lighting in the frame it is), is not read: what it holds is whatever the memory had
		const bool readable = caster->drawn || mode.execute;
		// its views as 2D maps (an entry each, or one entry for a point light's 6: typeMap 2, deprecated), or a point light's as a cube
		int32_t index = -1;
		for ( auto& attachment : mode.renderTarget.attachments ) {
			if ( !( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) ) continue;
			if ( attachment.descriptor.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ) continue;
			if ( shadow.typeMap == MODE_CUBEMAP ) {
				index = cubeOffset + read.cube.size();
				read.cube.emplace_back().aliasAttachment( attachment );
			} else {
				if ( shadow.typeMap == MODE_SEPARATE_2DS ) LIMEN_MSG_WARNING("deprecated feature used: separate Texture2Ds for shadow maps");
				index = flatOffset + read.flat.size();
				for ( size_t v = 0; v < mode.renderTarget.views; ++v ) read.flat.emplace_back().aliasAttachment( attachment, v );
			}
			break;
		}
		// (no attachment yet: it is created in the renderer's tick, after this, and drawn then, but the table the lighting reads is filled now)
		shadow.map = readable && index >= 0 ? index : -1;
	}
	for ( auto& texture : read.cube ) texture.sampler.descriptor.filter.min = texture.sampler.descriptor.filter.mag = VK_FILTER_LINEAR;
	for ( auto& texture : read.flat ) texture.sampler.descriptor.filter.min = texture.sampler.descriptor.filter.mag = VK_FILTER_LINEAR;
	// the view's that were not given: their lights are gone, or cast none now
	for ( auto& caster : ::casters ) if ( caster.view == view && caster.mode && caster.given != call ) ::retire( caster );
}
// a view's, when it is given back
void ext::vulkan::releaseShadows( limen::renderer::ViewId view ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	for ( auto& caster : ::casters ) if ( caster.view == view ) ::retire( caster );
	::maps.erase( view );
}
// the maps a view reads this frame, in the order of their places in its table (after its scene's images)
void ext::vulkan::shadowMaps( limen::renderer::ViewId view, limen::stl::vector<ext::vulkan::Texture2D>& flat, limen::stl::vector<ext::vulkan::TextureCube>& cube ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	flat.clear(); cube.clear();
	auto it = ::maps.find( view );
	if ( it == ::maps.end() ) return;
	flat = it->second.flat;
	cube = it->second.cube;
}
// after the renderer's tick (the maps created this frame are initialized by then): the cameras of the ones drawn this frame; the ones let go of a tick ago destroyed; at the end, every one
void ext::vulkan::tickShadows( bool all ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		ext::vulkan::removeRenderMode( r.mode, true );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( all ) {
		for ( auto& caster : ::casters ) if ( caster.mode ) { ext::vulkan::removeRenderMode( caster.mode, true ); caster.mode = NULL; }
		::casters.clear(); ::modes.clear(); ::maps.clear();
		return;
	}
	for ( auto& caster : ::casters ) {
		if ( !caster.mode || !caster.mode->execute || !caster.mode->hasBuffer( "camera" ) ) continue;
		caster.mode->getBuffer( "camera" ).update( (const void*) &caster.viewports, sizeof( pod::Camera::Viewports ) );
	}
}
#endif
