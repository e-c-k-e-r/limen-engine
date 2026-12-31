#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include "backend.h"
#include <limen/utils/renderer/backend.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/graphic.h>
#include <limen/ext/opengl/rendermode.h>
#include <limen/utils/graphic/graphic.h>

#include <limen/ext/openvr/openvr.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/debug/profile.h>

#include <ostream>
#include <fstream>
#include <atomic>
#include <algorithm>

bool ext::opengl::settings::defaultStageBuffers = true;
bool ext::opengl::settings::defaultDeferBufferDestroy = true;
bool ext::opengl::settings::defaultCommandBufferWait = true;
// constexpr size_t ext::opengl::settings::maxViews = 6;
size_t ext::opengl::settings::viewCount = 1;

size_t ext::opengl::settings::scratchBufferAlignment = 0;
size_t ext::opengl::settings::scratchBufferInitialSize = 256;
size_t ext::opengl::settings::defaultTimeout = 100000000000;

limen::stl::vector<limen::stl::string> ext::opengl::settings::requestedDeviceFeatures;
limen::stl::vector<limen::stl::string> ext::opengl::settings::requestedDeviceExtensions;
limen::stl::vector<limen::stl::string> ext::opengl::settings::requestedInstanceExtensions;

ext::opengl::enums::Filter::type_t ext::opengl::settings::swapchainUpscaleFilter = ext::opengl::enums::Filter::LINEAR;

bool ext::opengl::settings::validation::enabled = false;
bool ext::opengl::settings::validation::messages = false;
bool ext::opengl::settings::validation::checkpoints = false;
limen::stl::vector<limen::stl::string> ext::opengl::settings::validation::filters;

bool ext::opengl::settings::experimental::rebuildOnTickBegin = false;
bool ext::opengl::settings::experimental::batchQueueSubmissions = false;
bool ext::opengl::settings::experimental::registerRenderMode = true;
bool ext::opengl::settings::experimental::skipRenderOnRebuild = false;

// not so experimental
bool ext::opengl::settings::invariant::waitOnRenderEnd = false;
bool ext::opengl::settings::invariant::individualPipelines = true;

#if LIMEN_ENV_DREAMCAST
bool ext::opengl::settings::invariant::multithreadedRecording = false;
#else
bool ext::opengl::settings::invariant::multithreadedRecording = true;
#endif

limen::stl::string ext::opengl::settings::invariant::deferredMode = "";

bool ext::opengl::settings::invariant::multiview = false;
// pipelines
bool ext::opengl::settings::pipelines::vsync = true;
bool ext::opengl::settings::pipelines::culling = false;

limen::stl::string ext::opengl::settings::pipelines::names::vsync = "vsync";
limen::stl::string ext::opengl::settings::pipelines::names::culling = "culling";

GLhandle(VkColorSpaceKHR) ext::opengl::settings::formats::colorSpace;
ext::opengl::enums::Format::type_t ext::opengl::settings::formats::color = ext::opengl::enums::Format::R8G8B8A8_UNORM;
ext::opengl::enums::Format::type_t ext::opengl::settings::formats::depth = ext::opengl::enums::Format::D32_SFLOAT;

ext::opengl::Device ext::opengl::device;
std::mutex ext::opengl::mutex;
std::mutex ext::opengl::immediateModeMutex;

uint32_t ext::opengl::states::currentBuffer = 0;
uint32_t ext::opengl::states::frameAccumulate = 0;
bool ext::opengl::states::frameAccumulateReset = false;

namespace {
	pod::Image* capture = NULL; // screenshot(): the frame being drawn, read before it is swapped in

	limen::stl::vector<ext::opengl::RenderMode*> fetchRenderModes( bool initGraphics = false ) {
		auto& scene = limen::scene::current(); 
		auto graph = scene.getGraph();

		limen::stl::vector<ext::opengl::RenderMode*> renderModes = ext::opengl::renderModes;

		// group by category
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<ext::opengl::RenderMode*>> renderModesMap;
		for ( auto* renderMode : renderModes ) {
			renderModesMap[renderMode->getName()].emplace_back( renderMode );
		}

		// empty
		renderModes = {};

		// order the end rendermodes in a specific way: Gui -> Deferred -> Swapchain
		limen::stl::vector<ext::opengl::RenderMode*> end;

		if ( renderModesMap.count("Gui") > 0 ) {
			end.insert( end.end(), renderModesMap["Gui"].begin(), renderModesMap["Gui"].end() );
			renderModesMap.erase("Gui");
		}
		if ( renderModesMap.count("") > 0 ) {
			end.insert( end.end(), renderModesMap[""].begin(), renderModesMap[""].end() );
			renderModesMap.erase("");
		}
		if ( renderModesMap.count("Swapchain") > 0 ) {
			end.insert( end.end(), renderModesMap["Swapchain"].begin(), renderModesMap["Swapchain"].end() );
			renderModesMap.erase("Swapchain");
		}

		for ( auto& pair : renderModesMap ) {
			renderModes.insert( renderModes.end(), pair.second.begin(), pair.second.end() );
		}
		renderModes.insert( renderModes.end(), end.begin(), end.end() );

		return renderModes;
	}
}

limen::ThreadUnique<ext::opengl::RenderMode*> ext::opengl::currentRenderMode;

limen::stl::vector<ext::opengl::RenderMode*> ext::opengl::renderModes = {
	new ext::opengl::BaseRenderMode,
};

limen::stl::unordered_map<limen::stl::string, ext::opengl::RenderMode*> ext::opengl::renderModesMap;

limen::stl::string ext::opengl::errorString() {
	return ext::opengl::errorString(glGetError());
}
limen::stl::string ext::opengl::errorString( GLenum error ) {
	limen::stl::string str = "";
	if (error == GL_NO_ERROR) return str;
#if LIMEN_ENV_DREAMCAST
#else
	const GLubyte* bytes = gluErrorString(error);
	str = reinterpret_cast<const char*>(bytes);
#endif
	return str;
}

/////
bool ext::opengl::hasRenderMode( const limen::stl::string& name, bool isName ) {
	if ( isName && ext::opengl::renderModesMap.count(name) > 0 ) return true;
	auto renderModes = ::fetchRenderModes();
	for ( auto& renderMode: renderModes ) {
		if ( isName && renderMode->getName() == name ) return true;
		else if ( renderMode->getType() == name ) return true;
	}
	return false;
}

ext::opengl::RenderMode& ext::opengl::addRenderMode( ext::opengl::RenderMode* mode, const limen::stl::string& name ) {
	mode->metadata.name = name;
	renderModesMap[name] = renderModes.emplace_back(mode);
	
	ext::opengl::states::rebuild = true;
	return *mode;
}
ext::opengl::RenderMode& ext::opengl::getRenderMode( const limen::stl::string& name, bool isName ) {
	if ( isName && renderModesMap.count(name) > 0 ) return *renderModesMap[name];
	auto renderModes = ::fetchRenderModes();
	RenderMode* target = renderModes[0];
	for ( auto& renderMode: renderModes ) {
		if ( isName ) {
			if ( renderMode->getName() == "" )  target = renderMode;
			if ( renderMode->getName() == name ) {
				target = renderMode;
				break;
			}
		} else {
			if ( renderMode->getType() == name ) {
				target = renderMode;
				break;
			}
		}
	}
//	VK_VALIDATION_MESSAGE("Requesting RenderMode `" << name << "`, got `" << target->getName() << "` (" << target->getType() << ")");
	return *target;
}
limen::stl::vector<ext::opengl::RenderMode*> ext::opengl::getRenderModes( const limen::stl::string& name, bool isName ) {
	if ( isName && renderModesMap.count(name) > 0 ) return { renderModesMap[name] };
	return ext::opengl::getRenderModes(limen::stl::vector<limen::stl::string>{name}, isName);
}
limen::stl::vector<ext::opengl::RenderMode*> ext::opengl::getRenderModes( const limen::stl::vector<limen::stl::string>& names, bool isName ) {
	limen::stl::vector<RenderMode*> targets;
	auto renderModes = ::fetchRenderModes();
#if 1
	// this way keeps the render mode ordered as requested
	for ( auto& name : names ) {
		for ( auto& renderMode: renderModes ) {
			if ( (isName && renderMode->getName() == name) || (!isName && renderMode->getType() == name) ) {
				targets.emplace_back( renderMode );
			}
		}
	}
#else
	for ( auto& renderMode: renderModes ) {
		if ( ( isName && std::find(names.begin(), names.end(), renderMode->getName()) != names.end() ) || std::find(names.begin(), names.end(), renderMode->getType()) != names.end() ) {
			targets.push_back(renderMode);
		}
	}
#endif
	return targets;
}
void ext::opengl::unregisterRenderMode( ext::opengl::RenderMode* mode ) {
	if ( !mode ) return;
	renderModes.erase( std::remove( renderModes.begin(), renderModes.end(), mode ), renderModes.end() );
	auto named = renderModesMap.find( mode->getName() );
	if ( named != renderModesMap.end() && named->second == mode ) renderModesMap.erase( named ); // (the name may be another's by now)
	ext::opengl::states::rebuild = true;
}
void ext::opengl::removeRenderMode( ext::opengl::RenderMode* mode, bool free ) {
	if ( !mode ) return;
	unregisterRenderMode( mode );
	mode->destroy();
	if ( free ) delete mode;
}
ext::opengl::RenderMode* ext::opengl::getCurrentRenderMode() {
	return getCurrentRenderMode( limen::thread::current_id() );
}
ext::opengl::RenderMode* ext::opengl::getCurrentRenderMode( limen::thread::id_t id ) {
//	bool exists = ext::opengl::currentRenderMode.has(id);
//	auto& currentRenderMode = ext::opengl::currentRenderMode.get(id);
//	return currentRenderMode;
	return ext::opengl::currentRenderMode.get(id);
}
void ext::opengl::setCurrentRenderMode( ext::opengl::RenderMode* renderMode ) {
	return setCurrentRenderMode( renderMode, limen::thread::current_id() );
}
void ext::opengl::setCurrentRenderMode( ext::opengl::RenderMode* renderMode, limen::thread::id_t id ) {
	ext::opengl::currentRenderMode.get(id) = renderMode;
}

void ext::opengl::initialize() {
	if ( ext::opengl::renderModes.empty() ) ext::opengl::renderModes.emplace_back( new ext::opengl::BaseRenderMode ); // (the swapchain's: recreated after a restart, destroy took it)
	device.window = limen::renderer::window;
	device.initialize();
	ext::opengl::CommandBuffer::forgetState();
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
	ext::opengl::bindModules();
#endif
	// swapchain.initialize( device );
	if ( limen::io::exists("tex://missing.png") ) {
		pod::Image image;
		limen::image::open( image, "tex://missing.png" );

		Texture2D::empty.sampler.descriptor.filter.min = ext::opengl::enums::Filter::NEAREST;
		Texture2D::empty.sampler.descriptor.filter.mag = ext::opengl::enums::Filter::NEAREST;
		Texture2D::empty.loadFromImage( image );
	} else {
		// hard coded missing texture if not provided
		limen::stl::vector<uint8_t> pixels = { 
			255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255,
			255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255,
			255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255,
			255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255,
			0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255,
			0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255,
			0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255,
			0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 0,   0,   0, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255, 255,   0, 255, 255,
		};
		Texture2D::empty.sampler.descriptor.filter.min = ext::opengl::enums::Filter::NEAREST;
		Texture2D::empty.sampler.descriptor.filter.mag = ext::opengl::enums::Filter::NEAREST;
		Texture2D::empty.fromBuffers( (void*) &pixels[0], pixels.size(), limen::renderer::enums::Format::R8G8B8A8_UNORM, 2, 2 );
	}

	for ( auto& renderMode : renderModes ) {
		if ( !renderMode ) continue;
		renderMode->initialize(device);
	}
	
	auto tasks = limen::thread::schedule(settings::invariant::multithreadedRecording);
	for ( auto& renderMode : renderModes ) { if ( !renderMode ) continue;
		tasks.queue([renderMode]{
			if ( settings::invariant::individualPipelines ) renderMode->bindPipelines();
			renderMode->createCommandBuffers();
		});
	}
	limen::thread::execute( tasks );

	// bind shaders
}
namespace {
	// a mode that records the graphic: the one it names (a Deferred by its name, a RenderTarget by its target: what their records walk), or one
	// with a pipeline for it in a pass
	bool records( ext::opengl::RenderMode& mode, const ext::opengl::Graphic& graphic ) {
		if ( graphic.descriptor.renderMode == mode.getName() || graphic.descriptor.renderMode == mode.getTarget() ) return true;
		for ( size_t pass = 0; pass < mode.renderTarget.passes.size(); ++pass ) {
			const auto descriptor = mode.bindGraphicDescriptor( graphic.descriptor, pass );
			if ( !descriptor.invalidated && graphic.hasPipeline( descriptor ) ) return true;
		}
		return false;
	}
}
void ext::opengl::adoptGraphic( ext::opengl::Graphic& graphic ) {
	const limen::stl::vector<ext::opengl::Graphic*> one = { &graphic };
	for ( auto* mode : ::fetchRenderModes() ) {
		if ( !mode || !mode->device ) continue;
		mode->bindPipelines( one );
		if ( !mode->rerecord && ::records( *mode, graphic ) ) mode->rerecord = true;
	}
}
void ext::opengl::tick(){
	ext::opengl::mutex.lock();
	
	if ( ext::opengl::states::resized ) {
		synchronize(0b11);
		ext::opengl::states::rebuild = true;
	//	::skip = true;
	}
	if ( ext::opengl::settings::experimental::rebuildOnTickBegin ) {
		ext::opengl::states::rebuild = true;
	}

	auto renderModes = ::fetchRenderModes();
	for ( auto& renderMode : renderModes ) { LIMEN_PROFILE_ZONE("gl mode tick");
		if ( !renderMode ) continue;
		if ( renderMode->executed && !renderMode->execute ) continue;
		if ( !renderMode->device ) {
			renderMode->initialize(ext::opengl::device);
			ext::opengl::states::rebuild = true;
		}
		renderMode->tick();
	}

	{ LIMEN_PROFILE_ZONE("gl new graphics");
		limen::stl::vector<ext::opengl::Graphic*> graphics;
		ext::opengl::immediateGraphics( graphics, false );
		for ( auto* graphic : graphics ) { graphic->initializePipeline(); ext::opengl::adoptGraphic( *graphic ); }
	}
	{
		// the graph's drawables, the backend's: as the entities' graphics
		limen::stl::vector<ext::opengl::Graphic*> graphics;
		ext::opengl::drawableGraphics( graphics, false );
		for ( auto* graphic : graphics ) { graphic->initializePipeline(); ext::opengl::adoptGraphic( *graphic ); }
	#if LIMEN_USE_OPENGL_FIXED_FUNCTION
		graphics.clear();
		ext::opengl::drawableGraphics( graphics, true );
		for ( auto* graphic : graphics ) for ( const auto& shader : graphic->material.shaders ) if ( shader.module ) { LIMEN_PROFILE_ZONE("gl cpu shader"); shader.execute( *graphic ); }
	#endif
	}

	// what the modes record changed (a drawable whose mesh or scene came to be, one gone, one hidden or shown): they record again, as they would
	// have each frame
	{
		static limen::stl::vector<ext::opengl::Graphic*> drawn; // (the renderer's tick is one thread's)
		static uint64_t last = 0;
		drawn.clear();
		ext::opengl::immediateGraphics( drawn );
		ext::opengl::drawableGraphics( drawn );
		uint64_t signature = 1469598103934665603ull ^ drawn.size();
		for ( auto* graphic : drawn ) signature = ( signature ^ (uint64_t) (uintptr_t) graphic ) * 1099511628211ull;
		if ( signature != last ) { last = signature; ext::opengl::states::rerecord = true; }
	}

	LIMEN_PROFILE_ZONE("gl record");
	if ( ext::opengl::states::rerecord ) { for ( auto& renderMode : renderModes ) if ( renderMode ) renderMode->rerecord = true; ext::opengl::states::rerecord = false; }
	auto tasks = limen::thread::schedule( settings::invariant::multithreadedRecording );
	for ( auto& renderMode : renderModes ) { if ( !renderMode ) continue;
		// one not drawn now (a shadow map nothing changed for) records again before it is next drawn: what its commands drew may be gone by then
		if ( renderMode->executed && !renderMode->execute ) { if ( ext::opengl::states::rebuild ) renderMode->rebuild = true; continue; }
		// (`profile counters`: which render modes are rebuilt or re-recorded, and why, as Vulkan's)
		if ( limen::profile::enabled ) {
			if ( ext::opengl::states::rebuild ) limen::profile::count( FMT_FORMAT( "renderer rebuild (global flag): {}", renderMode->getName() ).c_str() );
			else if ( renderMode->rebuild ) limen::profile::count( FMT_FORMAT( "renderer rebuild (its own flag): {}", renderMode->getName() ).c_str() );
			else if ( renderMode->rerecord ) limen::profile::count( FMT_FORMAT( "renderer re-record: {}", renderMode->getName() ).c_str() );
		}
		if ( ext::opengl::states::rebuild || renderMode->rebuild ) tasks.queue([renderMode]{
			renderMode->bindPipelines();
			renderMode->createCommandBuffers();
		});
		else if ( renderMode->rerecord ) tasks.queue([renderMode]{
			renderMode->createCommandBuffers();
		});
	} 

	limen::thread::execute( tasks );

//	if ( ext::opengl::states::rebuild && ext::opengl::settings::experimental::skipRenderOnRebuild ) ::skip = true;
	
	ext::opengl::states::rebuild = false;
	ext::opengl::states::resized = false;

	ext::opengl::mutex.unlock();
}
void ext::opengl::render(){
	ext::opengl::mutex.lock();
#if !LIMEN_ENV_DREAMCAST
	ext::opengl::device.activateContext();
#endif
	auto transient = std::move(ext::opengl::device.transient);
	ext::opengl::gatherFeeds();

	// the Gui's last: one framebuffer, and the scene's clears it
	auto ordered = renderModes;
	std::stable_partition( ordered.begin(), ordered.end(), []( const ext::opengl::RenderMode* mode ) { return !mode || mode->getName() != "Gui"; } );
	for ( auto& renderMode : ordered ) {
		if ( !renderMode || !renderMode->execute ) continue;
		ext::opengl::setCurrentRenderMode( renderMode );

		//limen::graph::render();
		{ LIMEN_PROFILE_ZONE("gl scene render"); limen::scene::render(); }
		{ LIMEN_PROFILE_ZONE("gl mode render"); renderMode->render(); }

		ext::opengl::setCurrentRenderMode(NULL);
	}

	if ( ext::opengl::settings::invariant::waitOnRenderEnd ) synchronize();

#if !LIMEN_USE_OPENGL_GLDC
	if ( ::capture && device.window ) {
		auto size = device.window->getSize();
		if ( size.x > 0 && size.y > 0 ) {
			pod::Image::container_t pixels( (size_t) size.x * size.y * 4 );
			glPixelStorei( GL_PACK_ALIGNMENT, 1 );
			glReadBuffer( GL_BACK );
			glReadPixels( 0, 0, size.x, size.y, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data() );
			for ( size_t i = 3; i < pixels.size(); i += 4 ) pixels[i] = 255; // cleared to 0 alpha
			limen::image::load( *::capture, pixels, { (uint32_t) size.x, (uint32_t) size.y }, 8, 4, true );
		}
		::capture = NULL;
	}
#endif

	{
	#if LIMEN_ENV_DREAMCAST
		#if LIMEN_USE_OPENGL_GLDC
			glKosSwapBuffers();
		#else
			glutSwapBuffers();
		#endif
	#else
		device.activateContext().display();
	#endif
	}

#if LIMEN_USE_OPENVR
	// if ( ext::openvr::context ) ext::openvr::postSubmit();
#endif

	// cleanup in-flight buffers
	for ( auto& buffer : transient.buffers ) buffer.destroy(false);
	transient.buffers.clear();

	for ( auto& texture : transient.textures ) texture.destroy(false);
	transient.textures.clear();

	ext::opengl::mutex.unlock();
}
void ext::opengl::destroy() {
	ext::opengl::mutex.lock();
	synchronize();

	Texture2D::empty.destroy();
	for ( auto& renderMode : renderModes ) {
		if ( !renderMode ) continue;
		renderMode->destroy();
		delete renderMode; // (what is left is the backend's own: the swapchain's; the Gui's and the views' went before)
	}
	renderModes.clear();
	renderModesMap.clear();
//	swapchain.destroy();
	device.destroy();
	ext::opengl::mutex.unlock();
}
void ext::opengl::synchronize( uint8_t flag ) {
	if ( flag & 0b01 ) {
		for ( auto& renderMode : renderModes ) {
			if ( !renderMode ) continue;
			if ( !renderMode->execute ) continue;
			renderMode->synchronize();
		}
	}
	if ( flag & 0b10 ) {
		glFlush();
	}
}
limen::stl::string ext::opengl::allocatorStats(){
	return "";
}
pod::Image ext::opengl::screenshot() {
	pod::Image image;
#if !LIMEN_USE_OPENGL_GLDC
	if ( !device.window ) return image;
	// a frame drawn now and read before its swap: a window's front buffer is not readable everywhere (Mesa)
	::capture = &image;
	ext::opengl::render();
	::capture = NULL;
#endif
	return image;
}
ext::opengl::enums::Format::type_t ext::opengl::formatFromString( const limen::stl::string& string ) {
	limen::stl::unordered_map<limen::stl::string,ext::opengl::enums::Format::type_t> table = {
		{ "UNDEFINED", ext::opengl::enums::Format::UNDEFINED },
		{ "R4G4_UNORM_PACK8", ext::opengl::enums::Format::R4G4_UNORM_PACK8 },
		{ "R4G4B4A4_UNORM_PACK16", ext::opengl::enums::Format::R4G4B4A4_UNORM_PACK16 },
		{ "B4G4R4A4_UNORM_PACK16", ext::opengl::enums::Format::B4G4R4A4_UNORM_PACK16 },
		{ "R5G6B5_UNORM_PACK16", ext::opengl::enums::Format::R5G6B5_UNORM_PACK16 },
		{ "B5G6R5_UNORM_PACK16", ext::opengl::enums::Format::B5G6R5_UNORM_PACK16 },
		{ "R5G5B5A1_UNORM_PACK16", ext::opengl::enums::Format::R5G5B5A1_UNORM_PACK16 },
		{ "B5G5R5A1_UNORM_PACK16", ext::opengl::enums::Format::B5G5R5A1_UNORM_PACK16 },
		{ "A1R5G5B5_UNORM_PACK16", ext::opengl::enums::Format::A1R5G5B5_UNORM_PACK16 },
		{ "R8_UNORM", ext::opengl::enums::Format::R8_UNORM },
		{ "R8_SNORM", ext::opengl::enums::Format::R8_SNORM },
		{ "R8_USCALED", ext::opengl::enums::Format::R8_USCALED },
		{ "R8_SSCALED", ext::opengl::enums::Format::R8_SSCALED },
		{ "R8_UINT", ext::opengl::enums::Format::R8_UINT },
		{ "R8_SINT", ext::opengl::enums::Format::R8_SINT },
		{ "R8_SRGB", ext::opengl::enums::Format::R8_SRGB },
		{ "R8G8_UNORM", ext::opengl::enums::Format::R8G8_UNORM },
		{ "R8G8_SNORM", ext::opengl::enums::Format::R8G8_SNORM },
		{ "R8G8_USCALED", ext::opengl::enums::Format::R8G8_USCALED },
		{ "R8G8_SSCALED", ext::opengl::enums::Format::R8G8_SSCALED },
		{ "R8G8_UINT", ext::opengl::enums::Format::R8G8_UINT },
		{ "R8G8_SINT", ext::opengl::enums::Format::R8G8_SINT },
		{ "R8G8_SRGB", ext::opengl::enums::Format::R8G8_SRGB },
		{ "R8G8B8_UNORM", ext::opengl::enums::Format::R8G8B8_UNORM },
		{ "R8G8B8_SNORM", ext::opengl::enums::Format::R8G8B8_SNORM },
		{ "R8G8B8_USCALED", ext::opengl::enums::Format::R8G8B8_USCALED },
		{ "R8G8B8_SSCALED", ext::opengl::enums::Format::R8G8B8_SSCALED },
		{ "R8G8B8_UINT", ext::opengl::enums::Format::R8G8B8_UINT },
		{ "R8G8B8_SINT", ext::opengl::enums::Format::R8G8B8_SINT },
		{ "R8G8B8_SRGB", ext::opengl::enums::Format::R8G8B8_SRGB },
		{ "B8G8R8_UNORM", ext::opengl::enums::Format::B8G8R8_UNORM },
		{ "B8G8R8_SNORM", ext::opengl::enums::Format::B8G8R8_SNORM },
		{ "B8G8R8_USCALED", ext::opengl::enums::Format::B8G8R8_USCALED },
		{ "B8G8R8_SSCALED", ext::opengl::enums::Format::B8G8R8_SSCALED },
		{ "B8G8R8_UINT", ext::opengl::enums::Format::B8G8R8_UINT },
		{ "B8G8R8_SINT", ext::opengl::enums::Format::B8G8R8_SINT },
		{ "B8G8R8_SRGB", ext::opengl::enums::Format::B8G8R8_SRGB },
		{ "R8G8B8A8_UNORM", ext::opengl::enums::Format::R8G8B8A8_UNORM },
		{ "R8G8B8A8_SNORM", ext::opengl::enums::Format::R8G8B8A8_SNORM },
		{ "R8G8B8A8_USCALED", ext::opengl::enums::Format::R8G8B8A8_USCALED },
		{ "R8G8B8A8_SSCALED", ext::opengl::enums::Format::R8G8B8A8_SSCALED },
		{ "R8G8B8A8_UINT", ext::opengl::enums::Format::R8G8B8A8_UINT },
		{ "R8G8B8A8_SINT", ext::opengl::enums::Format::R8G8B8A8_SINT },
		{ "R8G8B8A8_SRGB", ext::opengl::enums::Format::R8G8B8A8_SRGB },
		{ "B8G8R8A8_UNORM", ext::opengl::enums::Format::B8G8R8A8_UNORM },
		{ "B8G8R8A8_SNORM", ext::opengl::enums::Format::B8G8R8A8_SNORM },
		{ "B8G8R8A8_USCALED", ext::opengl::enums::Format::B8G8R8A8_USCALED },
		{ "B8G8R8A8_SSCALED", ext::opengl::enums::Format::B8G8R8A8_SSCALED },
		{ "B8G8R8A8_UINT", ext::opengl::enums::Format::B8G8R8A8_UINT },
		{ "B8G8R8A8_SINT", ext::opengl::enums::Format::B8G8R8A8_SINT },
		{ "B8G8R8A8_SRGB", ext::opengl::enums::Format::B8G8R8A8_SRGB },
		{ "A8B8G8R8_UNORM_PACK32", ext::opengl::enums::Format::A8B8G8R8_UNORM_PACK32 },
		{ "A8B8G8R8_SNORM_PACK32", ext::opengl::enums::Format::A8B8G8R8_SNORM_PACK32 },
		{ "A8B8G8R8_USCALED_PACK32", ext::opengl::enums::Format::A8B8G8R8_USCALED_PACK32 },
		{ "A8B8G8R8_SSCALED_PACK32", ext::opengl::enums::Format::A8B8G8R8_SSCALED_PACK32 },
		{ "A8B8G8R8_UINT_PACK32", ext::opengl::enums::Format::A8B8G8R8_UINT_PACK32 },
		{ "A8B8G8R8_SINT_PACK32", ext::opengl::enums::Format::A8B8G8R8_SINT_PACK32 },
		{ "A8B8G8R8_SRGB_PACK32", ext::opengl::enums::Format::A8B8G8R8_SRGB_PACK32 },
		{ "A2R10G10B10_UNORM_PACK32", ext::opengl::enums::Format::A2R10G10B10_UNORM_PACK32 },
		{ "A2R10G10B10_SNORM_PACK32", ext::opengl::enums::Format::A2R10G10B10_SNORM_PACK32 },
		{ "A2R10G10B10_USCALED_PACK32", ext::opengl::enums::Format::A2R10G10B10_USCALED_PACK32 },
		{ "A2R10G10B10_SSCALED_PACK32", ext::opengl::enums::Format::A2R10G10B10_SSCALED_PACK32 },
		{ "A2R10G10B10_UINT_PACK32", ext::opengl::enums::Format::A2R10G10B10_UINT_PACK32 },
		{ "A2R10G10B10_SINT_PACK32", ext::opengl::enums::Format::A2R10G10B10_SINT_PACK32 },
		{ "A2B10G10R10_UNORM_PACK32", ext::opengl::enums::Format::A2B10G10R10_UNORM_PACK32 },
		{ "A2B10G10R10_SNORM_PACK32", ext::opengl::enums::Format::A2B10G10R10_SNORM_PACK32 },
		{ "A2B10G10R10_USCALED_PACK32", ext::opengl::enums::Format::A2B10G10R10_USCALED_PACK32 },
		{ "A2B10G10R10_SSCALED_PACK32", ext::opengl::enums::Format::A2B10G10R10_SSCALED_PACK32 },
		{ "A2B10G10R10_UINT_PACK32", ext::opengl::enums::Format::A2B10G10R10_UINT_PACK32 },
		{ "A2B10G10R10_SINT_PACK32", ext::opengl::enums::Format::A2B10G10R10_SINT_PACK32 },
		{ "R16_UNORM", ext::opengl::enums::Format::R16_UNORM },
		{ "R16_SNORM", ext::opengl::enums::Format::R16_SNORM },
		{ "R16_USCALED", ext::opengl::enums::Format::R16_USCALED },
		{ "R16_SSCALED", ext::opengl::enums::Format::R16_SSCALED },
		{ "R16_UINT", ext::opengl::enums::Format::R16_UINT },
		{ "R16_SINT", ext::opengl::enums::Format::R16_SINT },
		{ "R16_SFLOAT", ext::opengl::enums::Format::R16_SFLOAT },
		{ "R16G16_UNORM", ext::opengl::enums::Format::R16G16_UNORM },
		{ "R16G16_SNORM", ext::opengl::enums::Format::R16G16_SNORM },
		{ "R16G16_USCALED", ext::opengl::enums::Format::R16G16_USCALED },
		{ "R16G16_SSCALED", ext::opengl::enums::Format::R16G16_SSCALED },
		{ "R16G16_UINT", ext::opengl::enums::Format::R16G16_UINT },
		{ "R16G16_SINT", ext::opengl::enums::Format::R16G16_SINT },
		{ "R16G16_SFLOAT", ext::opengl::enums::Format::R16G16_SFLOAT },
		{ "R16G16B16_UNORM", ext::opengl::enums::Format::R16G16B16_UNORM },
		{ "R16G16B16_SNORM", ext::opengl::enums::Format::R16G16B16_SNORM },
		{ "R16G16B16_USCALED", ext::opengl::enums::Format::R16G16B16_USCALED },
		{ "R16G16B16_SSCALED", ext::opengl::enums::Format::R16G16B16_SSCALED },
		{ "R16G16B16_UINT", ext::opengl::enums::Format::R16G16B16_UINT },
		{ "R16G16B16_SINT", ext::opengl::enums::Format::R16G16B16_SINT },
		{ "R16G16B16_SFLOAT", ext::opengl::enums::Format::R16G16B16_SFLOAT },
		{ "R16G16B16A16_UNORM", ext::opengl::enums::Format::R16G16B16A16_UNORM },
		{ "R16G16B16A16_SNORM", ext::opengl::enums::Format::R16G16B16A16_SNORM },
		{ "R16G16B16A16_USCALED", ext::opengl::enums::Format::R16G16B16A16_USCALED },
		{ "R16G16B16A16_SSCALED", ext::opengl::enums::Format::R16G16B16A16_SSCALED },
		{ "R16G16B16A16_UINT", ext::opengl::enums::Format::R16G16B16A16_UINT },
		{ "R16G16B16A16_SINT", ext::opengl::enums::Format::R16G16B16A16_SINT },
		{ "R16G16B16A16_SFLOAT", ext::opengl::enums::Format::R16G16B16A16_SFLOAT },
		{ "R32_UINT", ext::opengl::enums::Format::R32_UINT },
		{ "R32_SINT", ext::opengl::enums::Format::R32_SINT },
		{ "R32_SFLOAT", ext::opengl::enums::Format::R32_SFLOAT },
		{ "R32G32_UINT", ext::opengl::enums::Format::R32G32_UINT },
		{ "R32G32_SINT", ext::opengl::enums::Format::R32G32_SINT },
		{ "R32G32_SFLOAT", ext::opengl::enums::Format::R32G32_SFLOAT },
		{ "R32G32B32_UINT", ext::opengl::enums::Format::R32G32B32_UINT },
		{ "R32G32B32_SINT", ext::opengl::enums::Format::R32G32B32_SINT },
		{ "R32G32B32_SFLOAT", ext::opengl::enums::Format::R32G32B32_SFLOAT },
		{ "R32G32B32A32_UINT", ext::opengl::enums::Format::R32G32B32A32_UINT },
		{ "R32G32B32A32_SINT", ext::opengl::enums::Format::R32G32B32A32_SINT },
		{ "R32G32B32A32_SFLOAT", ext::opengl::enums::Format::R32G32B32A32_SFLOAT },
		{ "R64_UINT", ext::opengl::enums::Format::R64_UINT },
		{ "R64_SINT", ext::opengl::enums::Format::R64_SINT },
		{ "R64_SFLOAT", ext::opengl::enums::Format::R64_SFLOAT },
		{ "R64G64_UINT", ext::opengl::enums::Format::R64G64_UINT },
		{ "R64G64_SINT", ext::opengl::enums::Format::R64G64_SINT },
		{ "R64G64_SFLOAT", ext::opengl::enums::Format::R64G64_SFLOAT },
		{ "R64G64B64_UINT", ext::opengl::enums::Format::R64G64B64_UINT },
		{ "R64G64B64_SINT", ext::opengl::enums::Format::R64G64B64_SINT },
		{ "R64G64B64_SFLOAT", ext::opengl::enums::Format::R64G64B64_SFLOAT },
		{ "R64G64B64A64_UINT", ext::opengl::enums::Format::R64G64B64A64_UINT },
		{ "R64G64B64A64_SINT", ext::opengl::enums::Format::R64G64B64A64_SINT },
		{ "R64G64B64A64_SFLOAT", ext::opengl::enums::Format::R64G64B64A64_SFLOAT },
		{ "B10G11R11_UFLOAT_PACK32", ext::opengl::enums::Format::B10G11R11_UFLOAT_PACK32 },
		{ "E5B9G9R9_UFLOAT_PACK32", ext::opengl::enums::Format::E5B9G9R9_UFLOAT_PACK32 },
		{ "D16_UNORM", ext::opengl::enums::Format::D16_UNORM },
		{ "X8_D24_UNORM_PACK32", ext::opengl::enums::Format::X8_D24_UNORM_PACK32 },
		{ "D32_SFLOAT", ext::opengl::enums::Format::D32_SFLOAT },
		{ "S8_UINT", ext::opengl::enums::Format::S8_UINT },
		{ "D16_UNORM_S8_UINT", ext::opengl::enums::Format::D16_UNORM_S8_UINT },
		{ "D24_UNORM_S8_UINT", ext::opengl::enums::Format::D24_UNORM_S8_UINT },
		{ "D32_SFLOAT_S8_UINT", ext::opengl::enums::Format::D32_SFLOAT_S8_UINT },
		{ "BC1_RGB_UNORM_BLOCK", ext::opengl::enums::Format::BC1_RGB_UNORM_BLOCK },
		{ "BC1_RGB_SRGB_BLOCK", ext::opengl::enums::Format::BC1_RGB_SRGB_BLOCK },
		{ "BC1_RGBA_UNORM_BLOCK", ext::opengl::enums::Format::BC1_RGBA_UNORM_BLOCK },
		{ "BC1_RGBA_SRGB_BLOCK", ext::opengl::enums::Format::BC1_RGBA_SRGB_BLOCK },
		{ "BC2_UNORM_BLOCK", ext::opengl::enums::Format::BC2_UNORM_BLOCK },
		{ "BC2_SRGB_BLOCK", ext::opengl::enums::Format::BC2_SRGB_BLOCK },
		{ "BC3_UNORM_BLOCK", ext::opengl::enums::Format::BC3_UNORM_BLOCK },
		{ "BC3_SRGB_BLOCK", ext::opengl::enums::Format::BC3_SRGB_BLOCK },
		{ "BC4_UNORM_BLOCK", ext::opengl::enums::Format::BC4_UNORM_BLOCK },
		{ "BC4_SNORM_BLOCK", ext::opengl::enums::Format::BC4_SNORM_BLOCK },
		{ "BC5_UNORM_BLOCK", ext::opengl::enums::Format::BC5_UNORM_BLOCK },
		{ "BC5_SNORM_BLOCK", ext::opengl::enums::Format::BC5_SNORM_BLOCK },
		{ "BC6H_UFLOAT_BLOCK", ext::opengl::enums::Format::BC6H_UFLOAT_BLOCK },
		{ "BC6H_SFLOAT_BLOCK", ext::opengl::enums::Format::BC6H_SFLOAT_BLOCK },
		{ "BC7_UNORM_BLOCK", ext::opengl::enums::Format::BC7_UNORM_BLOCK },
		{ "BC7_SRGB_BLOCK", ext::opengl::enums::Format::BC7_SRGB_BLOCK },
		{ "ETC2_R8G8B8_UNORM_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8_UNORM_BLOCK },
		{ "ETC2_R8G8B8_SRGB_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8_SRGB_BLOCK },
		{ "ETC2_R8G8B8A1_UNORM_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8A1_UNORM_BLOCK },
		{ "ETC2_R8G8B8A1_SRGB_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8A1_SRGB_BLOCK },
		{ "ETC2_R8G8B8A8_UNORM_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8A8_UNORM_BLOCK },
		{ "ETC2_R8G8B8A8_SRGB_BLOCK", ext::opengl::enums::Format::ETC2_R8G8B8A8_SRGB_BLOCK },
		{ "EAC_R11_UNORM_BLOCK", ext::opengl::enums::Format::EAC_R11_UNORM_BLOCK },
		{ "EAC_R11_SNORM_BLOCK", ext::opengl::enums::Format::EAC_R11_SNORM_BLOCK },
		{ "EAC_R11G11_UNORM_BLOCK", ext::opengl::enums::Format::EAC_R11G11_UNORM_BLOCK },
		{ "EAC_R11G11_SNORM_BLOCK", ext::opengl::enums::Format::EAC_R11G11_SNORM_BLOCK },
		{ "ASTC_4x4_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_4x4_UNORM_BLOCK },
		{ "ASTC_4x4_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_4x4_SRGB_BLOCK },
		{ "ASTC_5x4_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_5x4_UNORM_BLOCK },
		{ "ASTC_5x4_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_5x4_SRGB_BLOCK },
		{ "ASTC_5x5_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_5x5_UNORM_BLOCK },
		{ "ASTC_5x5_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_5x5_SRGB_BLOCK },
		{ "ASTC_6x5_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_6x5_UNORM_BLOCK },
		{ "ASTC_6x5_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_6x5_SRGB_BLOCK },
		{ "ASTC_6x6_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_6x6_UNORM_BLOCK },
		{ "ASTC_6x6_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_6x6_SRGB_BLOCK },
		{ "ASTC_8x5_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_8x5_UNORM_BLOCK },
		{ "ASTC_8x5_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_8x5_SRGB_BLOCK },
		{ "ASTC_8x6_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_8x6_UNORM_BLOCK },
		{ "ASTC_8x6_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_8x6_SRGB_BLOCK },
		{ "ASTC_8x8_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_8x8_UNORM_BLOCK },
		{ "ASTC_8x8_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_8x8_SRGB_BLOCK },
		{ "ASTC_10x5_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_10x5_UNORM_BLOCK },
		{ "ASTC_10x5_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_10x5_SRGB_BLOCK },
		{ "ASTC_10x6_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_10x6_UNORM_BLOCK },
		{ "ASTC_10x6_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_10x6_SRGB_BLOCK },
		{ "ASTC_10x8_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_10x8_UNORM_BLOCK },
		{ "ASTC_10x8_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_10x8_SRGB_BLOCK },
		{ "ASTC_10x10_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_10x10_UNORM_BLOCK },
		{ "ASTC_10x10_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_10x10_SRGB_BLOCK },
		{ "ASTC_12x10_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_12x10_UNORM_BLOCK },
		{ "ASTC_12x10_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_12x10_SRGB_BLOCK },
		{ "ASTC_12x12_UNORM_BLOCK", ext::opengl::enums::Format::ASTC_12x12_UNORM_BLOCK },
		{ "ASTC_12x12_SRGB_BLOCK", ext::opengl::enums::Format::ASTC_12x12_SRGB_BLOCK }
	};
	return table[string];
}

namespace {
	// engine.ext.opengl, read once before initialize
	void configure( ext::json::Value& configRenderJson ) {
		auto& configRenderInvariantJson = configRenderJson["invariant"];
		auto& configRenderExperimentalJson = configRenderJson["experimental"];
		auto& configRenderPipelinesJson = configRenderJson["pipelines"];

		ext::opengl::settings::validation::enabled = configRenderJson["validation"]["enabled"].as( ext::opengl::settings::validation::enabled );
		ext::opengl::settings::validation::messages = configRenderJson["validation"]["messages"].as( ext::opengl::settings::validation::messages );
		ext::opengl::settings::validation::checkpoints = configRenderJson["validation"]["checkpoints"].as( ext::opengl::settings::validation::checkpoints );
		ext::opengl::settings::experimental::batchQueueSubmissions = configRenderExperimentalJson["batch queue submissions"].as( ext::opengl::settings::experimental::batchQueueSubmissions );
		ext::opengl::settings::experimental::rebuildOnTickBegin = configRenderExperimentalJson["rebuild on tick begin"].as( ext::opengl::settings::experimental::rebuildOnTickBegin );
		ext::opengl::settings::experimental::skipRenderOnRebuild = configRenderExperimentalJson["skip render on rebuild"].as( ext::opengl::settings::experimental::skipRenderOnRebuild );
		ext::opengl::settings::invariant::multithreadedRecording = configRenderInvariantJson["multithreaded recording"].as( ext::opengl::settings::invariant::multithreadedRecording );
		ext::opengl::settings::invariant::waitOnRenderEnd = configRenderInvariantJson["wait on render end"].as( ext::opengl::settings::invariant::waitOnRenderEnd );
		ext::opengl::settings::invariant::individualPipelines = configRenderInvariantJson["individual pipelines"].as( ext::opengl::settings::invariant::individualPipelines );
		ext::opengl::settings::invariant::deferredMode = configRenderInvariantJson["deferred mode"].as( ext::opengl::settings::invariant::deferredMode );
		ext::opengl::settings::pipelines::vsync = configRenderPipelinesJson["vsync"].as( ext::opengl::settings::pipelines::vsync );
		ext::opengl::settings::pipelines::culling = configRenderPipelinesJson["culling"].as( ext::opengl::settings::pipelines::culling );

		if ( ext::json::isArray( configRenderJson["framebuffer"]["size"] ) ) {
			limen::stl::string filter = limen::string::lowercase( configRenderJson["framebuffer"]["size"][2].as<limen::stl::string>() );

			if ( filter == "nearest" ) ext::opengl::settings::swapchainUpscaleFilter = ext::opengl::enums::Filter::NEAREST;
			else if ( filter == "linear" ) ext::opengl::settings::swapchainUpscaleFilter = ext::opengl::enums::Filter::LINEAR;
		}
	}


	const limen::renderer::Backend backend = {
		.name = "opengl",
		.configure = configure,
		.initialize = []{ ext::opengl::initialize(); ext::opengl::initializeOverlay(); },
		.tick = []{ { LIMEN_PROFILE_ZONE("gl drawables tick"); ext::opengl::tickDrawables(); ext::opengl::tickImmediates(); } ext::opengl::tick(); { LIMEN_PROFILE_ZONE("gl views tick"); ext::opengl::tickViews(); } }, // (drawables rebound to arrays the engine's tick grew, before anything is recorded)
		.render = ext::opengl::render,
		.synchronize = ext::opengl::synchronize,
		.flush = []{},
		.destroy = []{ ext::opengl::destroyOverlay(); ext::opengl::tickViews( true ); ext::opengl::destroy(); },
		.screenshot = []( limen::renderer::Capture kind ) { return kind == limen::renderer::Capture::FEED ? ext::opengl::feedScreenshot() : ext::opengl::screenshot(); }, // one framebuffer: the Gui's layer is not apart from the scene's
		.describe = ext::opengl::describe,
		.caps = { // (fixed function: none of the features yet)
			.streams = true,
			.minified = true,
		#if LIMEN_ENV_DREAMCAST
			.dtex = true, // (GLdc's)
		#endif
			.retained = true,
		},
		.createTexture = ext::opengl::createTexture,
		.updateTexture = ext::opengl::updateTexture,
		.destroyTexture = ext::opengl::destroyTexture,
		.overlay = ext::opengl::overlay,
		.worldText = ext::opengl::worldText,
		.debug = ext::opengl::debug,
		.worldSprites = ext::opengl::worldSprites,
		.createView = ext::opengl::createView,
		.destroyView = ext::opengl::destroyView,
		.setScale = ext::opengl::setScale,
		.setCamera = ext::opengl::setCamera,
		.setSettings = ext::opengl::setSettings,
		.setSky = ext::opengl::setSky,
		.setScene = ext::opengl::setScene,
	#if !LIMEN_ENV_DREAMCAST
		.setPortals = ext::opengl::setPortals, // (GLdc has no stencil)
	#endif
	#if !LIMEN_USE_OPENGL_GLDC
		.viewTexture = ext::opengl::viewTexture, // (GLdc copies nothing from the frame into a texture)
	#endif
		.createScene = ext::opengl::createScene,
		.destroyScene = ext::opengl::destroyScene,
		.uploadArray = ext::opengl::uploadArray,
		.setImages = ext::opengl::setImages,
		.registerMesh = ext::opengl::registerMesh,
		.updateMesh = ext::opengl::updateMesh,
		.destroyMesh = ext::opengl::destroyMesh,
		.addDrawable = ext::opengl::addDrawable,
		.removeDrawable = ext::opengl::removeDrawable,
		.updateDraws = ext::opengl::updateDraws,
	};
	[[maybe_unused]] const bool registered = limen::renderer::registerBackend( backend );
}

// for the console: its passes
limen::stl::string ext::opengl::describe() {
	limen::stl::string names;
	for ( auto* renderMode : ext::opengl::renderModes ) names += ( names.empty() ? "" : "," ) + renderMode->getName();
	return FMT_FORMAT( "renderModes={}", names.empty() ? "none" : names );
}
#endif
