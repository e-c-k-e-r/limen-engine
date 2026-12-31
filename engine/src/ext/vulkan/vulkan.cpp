#if LIMEN_USE_VULKAN

#include <limen/utils/debug/profile.h>
#include <limen/ext/vulkan/vulkan.h>
#include "backend.h"
#include <limen/utils/renderer/backend.h>
#include <limen/engine/ext.h>
#include <limen/ext/vulkan/texturetable.h>
#include <limen/ext/vulkan/async.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/rendermode.h>
#include <limen/utils/graphic/graphic.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/io/fmt.h>
#include <limen/ext/vulkan/configuration.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/init/init.h>

#include <limen/ext/openvr/openvr.h>
#if LIMEN_USE_OPENVR
#include <limen/ext/vulkan/rendermodes/vr.h>
#endif
#include <limen/ext/ffx/fsr.h>

#include <ostream>
#include <fstream>
#include <atomic>
#include <optional>

#if LIMEN_USE_CPPTRACE
#define VK_REGISTER_HANDLE( handle ) if ( ext::vulkan::settings::validation::checkpoints ) {\
	VK_VALIDATION_MESSAGE("Registered handle: {}: {}", TYPE_NAME(decltype(handle)), (void*) handle);\
	limen::stl::string id = cpptrace::generate_trace().to_string();\
	ext::vulkan::Resource<std::remove_cvref_t<decltype(handle)>>::add( handle, id ); \
}
#else
#define VK_REGISTER_HANDLE( X ) {};
#endif

namespace {
	struct AuxFences {
		limen::stl::vector<VkFence> graphics;
		limen::stl::vector<VkFence> compute;
	} auxFences;
	// textures let go, as Device::retired holds buffers: destroyed once `frames` more have been drawn
	struct RetiredTexture { ext::vulkan::Texture texture; uint32_t frames = 0; };
	limen::stl::vector<RetiredTexture> retiredTextures;
}

float ext::vulkan::settings::version = 1.3;

bool ext::vulkan::settings::defaultStageBuffers = true;
bool ext::vulkan::settings::defaultDeferBufferDestroy = true;
bool ext::vulkan::settings::defaultCommandBufferImmediate = false;
bool ext::vulkan::settings::nBufferedUbos = true;
size_t ext::vulkan::settings::defaultTimeout = UINT64_MAX; // 100000000000;

size_t ext::vulkan::settings::viewCount = 2;
size_t ext::vulkan::settings::gpuID = -1;
size_t ext::vulkan::settings::scratchBufferAlignment = 256;
size_t ext::vulkan::settings::scratchBufferInitialSize = 1024 * 1024;

VkFilter ext::vulkan::settings::swapchainUpscaleFilter = VK_FILTER_LINEAR;

bool ext::vulkan::settings::validation::enabled = false;
bool ext::vulkan::settings::validation::messages = false;
bool ext::vulkan::settings::validation::checkpoints = false;
limen::stl::vector<limen::stl::string> ext::vulkan::settings::validation::filters;

limen::stl::vector<limen::stl::string> ext::vulkan::settings::requested::deviceFeatures;
limen::stl::vector<limen::stl::string> ext::vulkan::settings::requested::deviceExtensions;
limen::stl::vector<limen::stl::string> ext::vulkan::settings::requested::instanceExtensions;
ext::json::Value ext::vulkan::settings::requested::featureChain;

// these go hand in hand for the above
bool ext::vulkan::settings::experimental::batchQueueSubmissions = true;

bool ext::vulkan::settings::experimental::rebuildOnTickBegin = false;
bool ext::vulkan::settings::experimental::enableMultiGPU = false;
bool ext::vulkan::settings::experimental::memoryBudgetBit = true;
bool ext::vulkan::settings::experimental::registerRenderMode = true;
bool ext::vulkan::settings::experimental::skipRenderOnRebuild = false;

// not so experimental
bool ext::vulkan::settings::invariant::waitOnRenderEnd = false;
bool ext::vulkan::settings::invariant::individualPipelines = true;
bool ext::vulkan::settings::invariant::multithreadedRecording = true;
bool ext::vulkan::settings::invariant::deviceAddressing = false;

limen::stl::string ext::vulkan::settings::invariant::deferredMode = "";

bool ext::vulkan::settings::invariant::multiview = true;
// pipelines
bool ext::vulkan::settings::pipelines::deferred = true;
bool ext::vulkan::settings::pipelines::vsync = true;
bool ext::vulkan::settings::pipelines::hdr = true;
bool ext::vulkan::settings::pipelines::culling = false;
bool ext::vulkan::settings::pipelines::occlusion = false;
bool ext::vulkan::settings::pipelines::bloom = false;
bool ext::vulkan::settings::pipelines::dof = false;
bool ext::vulkan::settings::pipelines::rt = false;
bool ext::vulkan::settings::pipelines::postProcess = false;
bool ext::vulkan::settings::pipelines::fsr = false;

limen::stl::string ext::vulkan::settings::pipelines::names::deferred = "deferred";
limen::stl::string ext::vulkan::settings::pipelines::names::vsync = "vsync";
limen::stl::string ext::vulkan::settings::pipelines::names::hdr = "hdr";
limen::stl::string ext::vulkan::settings::pipelines::names::culling = "culling";
limen::stl::string ext::vulkan::settings::pipelines::names::bloom = "bloom";
limen::stl::string ext::vulkan::settings::pipelines::names::dof = "dof";
limen::stl::string ext::vulkan::settings::pipelines::names::rt = "rt";
limen::stl::string ext::vulkan::settings::pipelines::names::postProcess = "postprocess";
limen::stl::string ext::vulkan::settings::pipelines::names::fsr = "fsr";

VkColorSpaceKHR ext::vulkan::settings::formats::colorSpace;
ext::vulkan::enums::Format::type_t ext::vulkan::settings::formats::color = ext::vulkan::enums::Format::R8G8B8A8_UNORM;
ext::vulkan::enums::Format::type_t ext::vulkan::settings::formats::depth = ext::vulkan::enums::Format::D32_SFLOAT;

ext::vulkan::Device ext::vulkan::device;
ext::vulkan::Allocator ext::vulkan::allocator;
ext::vulkan::Swapchain ext::vulkan::swapchain;
std::mutex ext::vulkan::mutex;

bool ext::vulkan::states::initialized = false;
uint32_t ext::vulkan::states::currentBuffer = 0;
uint32_t ext::vulkan::states::imageIndex = 0;
uint32_t ext::vulkan::states::frameAccumulate = 0;
bool ext::vulkan::states::frameAccumulateReset = false;
uint32_t ext::vulkan::states::frameSkip = 0;
std::atomic<bool> ext::vulkan::states::lost{ false };
bool ext::vulkan::deviceLost( VkResult res ) {
	if ( res != VK_ERROR_DEVICE_LOST && res != VK_TIMEOUT ) return false;
	if ( !ext::vulkan::states::lost.exchange( true ) ) LIMEN_MSG_ERROR( "Vulkan: the device was lost ({}): the renderer is made again at the next frame", ext::vulkan::errorString( res ) );
	return true;
}

limen::ThreadUnique<ext::vulkan::RenderMode*> ext::vulkan::currentRenderMode;

ext::vulkan::Buffer ext::vulkan::scratchBuffer;

limen::stl::vector<ext::vulkan::RenderMode*> ext::vulkan::renderModes = {
	new ext::vulkan::BaseRenderMode,
};
limen::stl::unordered_map<limen::stl::string, ext::vulkan::RenderMode*> ext::vulkan::renderModesMap;
std::atomic<size_t> ext::vulkan::renderModeRevision{ 0 };

namespace {
	const limen::stl::vector<ext::vulkan::RenderMode*>& fetchRenderModesCached();
	// (a copy: for the callers that keep the list or change what is in it while they use it)
	limen::stl::vector<ext::vulkan::RenderMode*> fetchRenderModes( bool initGraphics = false ) {
		return fetchRenderModesCached();
	}
	// The list itself, good until this thread asks again: for the ones that only look through it
	const limen::stl::vector<ext::vulkan::RenderMode*>& fetchRenderModesCached() {
		auto& scene = limen::scene::current(); 
		auto graph = scene.getGraph();

		// What this builds (the registered modes and the ones entities carry as components, grouped and ordered) only changes when a render mode is created, copied or destroyed
		// (renderModeRevision), the scene graph is a new snapshot, the registered list changes, or one is renamed. It was built again, with a walk of every entity, by each of the
		// ten or so callers a frame (tick, render, one per render mode in its own render, every getRenderMode(name) of a name that is not in the map).
		struct Cache {
			size_t revision = (size_t) -1;
			std::optional<decltype(graph)> snapshot;
			limen::stl::vector<ext::vulkan::RenderMode*> registered, result;
			limen::stl::vector<limen::stl::string> names; // (of `result`)
		};
		static thread_local Cache cache;
		const size_t revision = ext::vulkan::renderModeRevision.load();
		bool valid = cache.revision == revision && cache.snapshot && &cache.snapshot->get() == &graph.get() && cache.registered == ext::vulkan::renderModes;
		for ( size_t i = 0; valid && i < cache.result.size(); ++i ) valid = cache.result[i]->metadata.name == cache.names[i];
		if ( valid ) return cache.result;
		LIMEN_PROFILE_ZONE("renderer: render mode list rebuilt");

		limen::stl::vector<ext::vulkan::RenderMode*> renderModes = ext::vulkan::renderModes;

		// group by category
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<ext::vulkan::RenderMode*>> renderModesMap;
		for ( auto* renderMode : renderModes ) {
			renderModesMap[renderMode->getName()].emplace_back( renderMode );
		}

		// empty
		renderModes = {};

		// order the end rendermodes in a specific way: Gui -> Deferred -> Swapchain
		limen::stl::vector<ext::vulkan::RenderMode*> end;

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

		cache.revision = revision; cache.snapshot.emplace( graph ); cache.registered = ext::vulkan::renderModes; cache.result = renderModes;
		cache.names.clear(); for ( auto* renderMode : renderModes ) cache.names.emplace_back( renderMode->metadata.name );
		return cache.result;
	}
}

VkResult ext::vulkan::CreateDebugUtilsMessengerEXT(VkInstance instance, const VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo, const VkAllocationCallbacks* pAllocator, VkDebugUtilsMessengerEXT* pDebugMessenger) {
	auto func = (PFN_vkCreateDebugUtilsMessengerEXT) vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
	if ( func == nullptr ) return VK_ERROR_EXTENSION_NOT_PRESENT;
	return func(instance, pCreateInfo, pAllocator, pDebugMessenger);
}

void ext::vulkan::DestroyDebugUtilsMessengerEXT(VkInstance instance, VkDebugUtilsMessengerEXT debugMessenger, const VkAllocationCallbacks* pAllocator) {
	auto func = (PFN_vkDestroyDebugUtilsMessengerEXT) vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT");
	if (func != nullptr) func(instance, debugMessenger, pAllocator);
}

VKAPI_ATTR VkBool32 VKAPI_CALL ext::vulkan::debugCallback(
	VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
	VkDebugUtilsMessageTypeFlagsEXT messageType,
	const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
	void* pUserData
) {
	if ( !(messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ) return VK_FALSE;

	limen::stl::string message = pCallbackData->pMessage;
	for ( auto& filter : ext::vulkan::settings::validation::filters ) {
		if ( message.find(FMT_FORMAT("MessageID = {}", filter)) != limen::stl::string::npos ) return VK_FALSE;
	}
	LIMEN_MSG_ERROR("[Validation Layer] {}", message);
	return VK_FALSE;
}

limen::stl::string ext::vulkan::retrieveCheckpoint( VkQueue queue ) {
	if ( !ext::vulkan::settings::validation::checkpoints || !vkGetQueueCheckpointDataNV ) return "";
	uint32_t size = 0;
	vkGetQueueCheckpointDataNV(queue, &size, 0);

	limen::stl::vector<VkCheckpointDataNV> checkpoints(size, { VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV });
	vkGetQueueCheckpointDataNV(queue, &size, checkpoints.data());

	limen::stl::vector<limen::stl::string> strings;

	for ( auto& checkpoint : checkpoints ) {
		strings.emplace_back(FMT_FORMAT( "{} | {} | {}:\n{}", ::fmt::ptr(queue), checkpoint.stage, ::fmt::ptr(checkpoint.pCheckpointMarker), limen::checkpoint::traverse( (pod::Checkpoint*) checkpoint.pCheckpointMarker )));
	}

	return limen::string::join( strings, "\n" );
}
limen::stl::string ext::vulkan::errorString( VkResult result ) {
	switch ( result ) {
#define STR(r) case VK_ ##r: return #r
		STR(NOT_READY);
		STR(TIMEOUT);
		STR(EVENT_SET);
		STR(EVENT_RESET);
		STR(INCOMPLETE);
		STR(ERROR_OUT_OF_HOST_MEMORY);
		STR(ERROR_OUT_OF_DEVICE_MEMORY);
		STR(ERROR_INITIALIZATION_FAILED);
		STR(ERROR_DEVICE_LOST);
		STR(ERROR_MEMORY_MAP_FAILED);
		STR(ERROR_LAYER_NOT_PRESENT);
		STR(ERROR_EXTENSION_NOT_PRESENT);
		STR(ERROR_FEATURE_NOT_PRESENT);
		STR(ERROR_INCOMPATIBLE_DRIVER);
		STR(ERROR_TOO_MANY_OBJECTS);
		STR(ERROR_FORMAT_NOT_SUPPORTED);
		STR(ERROR_SURFACE_LOST_KHR);
		STR(ERROR_NATIVE_WINDOW_IN_USE_KHR);
		STR(SUBOPTIMAL_KHR);
		STR(ERROR_OUT_OF_DATE_KHR);
		STR(ERROR_INCOMPATIBLE_DISPLAY_KHR);
		STR(ERROR_VALIDATION_FAILED_EXT);
		STR(ERROR_INVALID_SHADER_NV);
#undef STR
	default:
		return FMT_FORMAT("UNKNOWN_ERROR: {}", result);
	}
}
VkSampleCountFlagBits ext::vulkan::sampleCount( uint8_t count ) {
	VkSampleCountFlags counts = std::min(ext::vulkan::device.properties.limits.framebufferColorSampleCounts, ext::vulkan::device.properties.limits.framebufferDepthSampleCounts);
	if ( count < counts ) counts = count;
	
	if ( counts & VK_SAMPLE_COUNT_64_BIT ) return VK_SAMPLE_COUNT_64_BIT;
	if ( counts & VK_SAMPLE_COUNT_32_BIT ) return VK_SAMPLE_COUNT_32_BIT;
	if ( counts & VK_SAMPLE_COUNT_16_BIT ) return VK_SAMPLE_COUNT_16_BIT;
	if ( counts & VK_SAMPLE_COUNT_8_BIT  ) return VK_SAMPLE_COUNT_8_BIT;
	if ( counts & VK_SAMPLE_COUNT_4_BIT  ) return VK_SAMPLE_COUNT_4_BIT;
	if ( counts & VK_SAMPLE_COUNT_2_BIT  ) return VK_SAMPLE_COUNT_2_BIT;
	return VK_SAMPLE_COUNT_1_BIT;
}
bool ext::vulkan::hasRenderMode( const limen::stl::string& name, bool isName ) {
	if ( isName && ext::vulkan::renderModesMap.count(name) > 0 ) return true;
	auto& renderModes = ::fetchRenderModesCached();
	for ( auto& renderMode: renderModes ) {
		if ( isName && renderMode->metadata.name == name ) return true;
		else if ( renderMode->getType() == name ) return true;
	}
	return false;
}

ext::vulkan::RenderMode& ext::vulkan::addRenderMode( ext::vulkan::RenderMode* mode, const limen::stl::string& name ) {
	mode->metadata.name = name;
	renderModesMap[name] = renderModes.emplace_back(mode);
	
	VK_VALIDATION_MESSAGE("Adding RenderMode: {} : {}", name, mode->getType());
	
/*
	// reorder
	if ( renderModesMap.count("Gui") > 0 ) {
		RenderMode& primary = *renderModesMap["Gui"]; // getRenderMode("Gui", true);
		auto it = std::find( renderModes.begin(), renderModes.end(), &primary );
		if ( it + 1 != renderModes.end() ) std::rotate( it, it + 1, renderModes.end() );
	}
	if ( renderModesMap.count("") > 0 ) {
		RenderMode& primary = *renderModesMap[""]; // getRenderMode("", true);
		auto it = std::find( renderModes.begin(), renderModes.end(), &primary );
		if ( it + 1 != renderModes.end() ) std::rotate( it, it + 1, renderModes.end() );
	}
	if ( renderModesMap.count("Swapchain") > 0 ) {
		RenderMode& primary = *renderModesMap["Swapchain"]; // getRenderMode("Swapchain", true);
		auto it = std::find( renderModes.begin(), renderModes.end(), &primary );
		if ( it + 1 != renderModes.end() ) std::rotate( it, it + 1, renderModes.end() );
	}
*/

	ext::vulkan::states::rebuild = true;
	return *mode;
}
ext::vulkan::RenderMode& ext::vulkan::getRenderMode( const limen::stl::string& name, bool isName ) {
	if ( isName && renderModesMap.count(name) > 0 ) return *renderModesMap[name];
	LIMEN_PROFILE_ZONE("renderer: getRenderMode (not in the map)");
	auto& renderModes = ::fetchRenderModesCached();
	RenderMode* target = renderModes[0];
	for ( auto& renderMode: renderModes ) {
		if ( isName ) {
			if ( renderMode->metadata.name == "" )  target = renderMode;
			if ( renderMode->metadata.name == name ) {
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
limen::stl::vector<ext::vulkan::RenderMode*> ext::vulkan::getRenderModes( const limen::stl::string& name, bool isName ) {
	if ( isName && renderModesMap.count(name) > 0 ) return { renderModesMap[name] };
	return ext::vulkan::getRenderModes(limen::stl::vector<limen::stl::string>{name}, isName);
}
limen::stl::vector<ext::vulkan::RenderMode*> ext::vulkan::getRenderModes( const limen::stl::vector<limen::stl::string>& names, bool isName ) {
	limen::stl::vector<RenderMode*> targets;
	auto& renderModes = ::fetchRenderModesCached();
#if 1
	// this way keeps the render mode ordered as requested
	for ( auto& name : names ) {
		for ( auto& renderMode: renderModes ) {
			if ( (isName && renderMode->metadata.name == name) || (!isName && renderMode->getType() == name) ) {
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
void ext::vulkan::unregisterRenderMode( ext::vulkan::RenderMode* mode ) {
	if ( !mode ) return;
	renderModes.erase( std::remove( renderModes.begin(), renderModes.end(), mode ), renderModes.end() );
	auto named = renderModesMap.find( mode->getName() );
	if ( named != renderModesMap.end() && named->second == mode ) renderModesMap.erase( named ); // (the name may be another's by now)
	ext::vulkan::states::rebuild = true;
}
void ext::vulkan::removeRenderMode( ext::vulkan::RenderMode* mode, bool free ) {
	if ( !mode ) return;
	unregisterRenderMode( mode );
	mode->destroy();
	if ( free ) delete mode;
}
ext::vulkan::RenderMode* ext::vulkan::getCurrentRenderMode() {
	return getCurrentRenderMode( limen::thread::current_id() );
}
ext::vulkan::RenderMode* ext::vulkan::getCurrentRenderMode( limen::thread::id_t id ) {
//	bool exists = ext::vulkan::currentRenderMode.has(id);
//	auto& currentRenderMode = ext::vulkan::currentRenderMode.get(id);
//	return currentRenderMode;
	return ext::vulkan::currentRenderMode.get(id);
}
void ext::vulkan::setCurrentRenderMode( ext::vulkan::RenderMode* renderMode ) {
	return setCurrentRenderMode( renderMode, limen::thread::current_id() );
}
void ext::vulkan::setCurrentRenderMode( ext::vulkan::RenderMode* renderMode, limen::thread::id_t id ) {
	ext::vulkan::currentRenderMode.get(id) = renderMode;
}

namespace {
	bool skip = false;
}

void ext::vulkan::initialize( bool soft ) {
	soft = false;
	ext::vulkan::states::lost = false;
//	ext::vulkan::mutex.lock();
	if ( ext::vulkan::renderModes.empty() ) { ext::vulkan::renderModes.emplace_back( new ext::vulkan::BaseRenderMode ); ++ext::vulkan::renderModeRevision; } // (the swapchain's: recreated after a restart, destroy took it)
#if LIMEN_USE_OPENVR
	if ( !ext::vulkan::renderModesMap.count( "VR" ) ) ext::vulkan::addRenderMode( new ext::vulkan::VrRenderMode(), "VR" ); // (the eyes': created with the renderer each time, destroy takes it)
#endif
	device.window = limen::renderer::window;
	if ( !soft ) {
		device.initialize();
		swapchain.initialize( device );
	}
	// (its shading traces rays where the device does: elsewhere as it would without)
	if ( ext::vulkan::settings::pipelines::rt && !ext::vulkan::canTrace() ) {
		LIMEN_MSG_WARNING( "Vulkan: rt is on, but the device does not trace rays (ray queries, acceleration structures): drawn without" );
		ext::vulkan::settings::pipelines::rt = false;
	}

	if ( ext::vulkan::settings::invariant::deviceAddressing ) {
		ext::vulkan::scratchBuffer.alignment = ext::vulkan::settings::scratchBufferAlignment;
		ext::vulkan::scratchBuffer.initialize( NULL, ext::vulkan::settings::scratchBufferInitialSize,
			ext::vulkan::enums::Buffer::ACCELERATION_STRUCTURE | ext::vulkan::enums::Buffer::ADDRESS | ext::vulkan::enums::Buffer::STORAGE
		);
	}
	
	if ( limen::io::exists("tex://missing.png") ) {
		pod::Image image;
		limen::image::open( image, "tex://missing.png" );

		Texture2D::empty.sampler.descriptor.filter.min = ext::vulkan::enums::Filter::NEAREST;
		Texture2D::empty.sampler.descriptor.filter.mag = ext::vulkan::enums::Filter::NEAREST;
		Texture2D::empty.loadFromImage( image );
	} else {
		// hard coded missing texture if not provided
		limen::stl::vector<uint8_t> pixels = { 
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
		};
		Texture2D::empty.sampler.descriptor.filter.min = VK_FILTER_NEAREST;
		Texture2D::empty.sampler.descriptor.filter.mag = VK_FILTER_NEAREST;
		Texture2D::empty.fromBuffers( (void*) &pixels[0], pixels.size(), ext::vulkan::enums::Format::R8G8B8A8_UNORM, 2, 2, ext::vulkan::device, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_LAYOUT_GENERAL );
	}
	{
		limen::stl::vector<uint8_t> pixels = { 
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,

			 255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
		};
		Texture3D::empty.sampler.descriptor.filter.min = VK_FILTER_NEAREST;
		Texture3D::empty.sampler.descriptor.filter.mag = VK_FILTER_NEAREST;
		Texture3D::empty.fromBuffers( (void*) &pixels[0], pixels.size(), ext::vulkan::enums::Format::R8G8B8A8_UNORM, 2, 2, 2, 1, ext::vulkan::device, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_LAYOUT_GENERAL );
	}
	{
		limen::stl::vector<uint8_t> pixels = { 
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
			
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
			
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
			
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
			
			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,

			255,   0, 255, 255,	  0,   0,   0, 255,
			  0,   0,   0, 255,	255,   0, 255, 255,
		};
		TextureCube::empty.sampler.descriptor.filter.min = VK_FILTER_NEAREST;
		TextureCube::empty.sampler.descriptor.filter.mag = VK_FILTER_NEAREST;
		TextureCube::empty.fromBuffers( (void*) &pixels[0], pixels.size(), ext::vulkan::enums::Format::R8G8B8A8_UNORM, 2, 2, 1, 6, ext::vulkan::device, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_LAYOUT_GENERAL );
	}
	{
		// (a uniform has a copy per frame: 16 KB each, room for a block up to that at a dynamic binding's offsets)
		const limen::stl::vector<uint8_t> zeros( 16 * 1024, 0 );
		Buffer::empty.initialize( (const void*) zeros.data(), zeros.size(), ext::vulkan::enums::Buffer::UNIFORM | ext::vulkan::enums::Buffer::STORAGE );
	}

	// the scene's textures, a set of their own (the render modes' pipelines use its layout); creates the missing textures its arrays are filled with
	ext::vulkan::textureTable().initialize( device );

	{
		::auxFences.graphics.resize( swapchain.buffers );
		::auxFences.compute.resize( swapchain.buffers );
		
		VkFenceCreateInfo fenceCreateInfo = {};
		fenceCreateInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
		fenceCreateInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		
		for ( auto& fence : ::auxFences.graphics ) {
			VK_CHECK_RESULT(vkCreateFence(device, &fenceCreateInfo, nullptr, &fence));
			VK_REGISTER_HANDLE( fence );
		}
		for ( auto& fence : ::auxFences.compute ) {
			VK_CHECK_RESULT(vkCreateFence(device, &fenceCreateInfo, nullptr, &fence));
			VK_REGISTER_HANDLE( fence );
		}
	}
	
	auto renderModes = ::fetchRenderModes();
	for ( auto& renderMode : renderModes ) {
		if ( !renderMode ) continue;
		renderMode->initialize(device);
	}

	auto tasks = limen::thread::schedule( settings::invariant::multithreadedRecording );
	for ( auto& renderMode : renderModes ) { if ( !renderMode ) continue;
		tasks.queue([renderMode]{
			if ( settings::invariant::individualPipelines ) renderMode->bindPipelines();
			renderMode->createCommandBuffers();
		});
	}
	limen::thread::execute( tasks );

#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	if ( settings::pipelines::fsr ) {
		ext::fsr::initialize();
	}
#endif

	ext::vulkan::states::initialized = true;
//	ext::vulkan::mutex.unlock();
}
void ext::vulkan::adoptGraphic( ext::vulkan::Graphic& graphic ) {
	limen::stl::vector<ext::vulkan::Graphic*> one = { &graphic };
	for ( auto* mode : ::fetchRenderModes() ) {
		if ( !mode || !mode->device ) continue;
		const size_t had = graphic.pipelines.size();
		mode->bindPipelines( one );
		if ( graphic.pipelines.size() != had ) mode->rerecord = true;
	}
}
void ext::vulkan::rerecordGraphic( const ext::vulkan::Graphic& graphic ) {
	for ( auto* mode : ::fetchRenderModes() ) {
		if ( !mode || !mode->device || mode->rerecord ) continue;
		for ( size_t pass = 0; pass < mode->renderTarget.passes.size() && !mode->rerecord; ++pass ) {
			if ( !mode->renderTarget.passes[pass].autoBuildPipeline ) continue;
			for ( const auto& pipeline : mode->metadata.pipelines ) {
				auto descriptor = mode->bindGraphicDescriptor( graphic.descriptor, pass );
				descriptor.pipeline = pipeline;
				if ( pipeline == settings::pipelines::names::culling || pipeline == "skinning" || pipeline == "particles" ) descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				if ( !descriptor.invalidated && graphic.hasPipeline( descriptor ) ) { mode->rerecord = true; break; }
			}
		}
	}
}
void ext::vulkan::tick() {
	if ( ext::vulkan::states::lost ) return; // (nothing goes to a lost device: the restart is the engine's, at the next frame)
//	ext::vulkan::mutex.lock();
	if ( ext::vulkan::states::resized ) {
		synchronize(0b11);
		ext::vulkan::states::rebuild = true;
		::skip = true;
	}
	if ( ext::vulkan::settings::experimental::rebuildOnTickBegin ) {
		ext::vulkan::states::rebuild = true;
	}

#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	ext::fsr::tick();
#endif
	
	auto renderModes = ::fetchRenderModes();
	for ( auto& renderMode : renderModes ) {
		if ( !renderMode ) continue;
		if ( renderMode->executed && !renderMode->execute ) continue;
		if ( !renderMode->device ) {
			renderMode->initialize(ext::vulkan::device);
			ext::vulkan::states::rebuild = true;
		}
		renderMode->tick();
	}

	{
		// world text, debug, then the backend's drawables: initialized once their named render mode exists, not against the fallback
		// trap: debug lines that asked for the scene's view before it existed got the gui's pass and kept it
		limen::stl::vector<ext::vulkan::Graphic*> pending;
		ext::vulkan::immediateGraphics( pending, false );
		ext::vulkan::drawableGraphics( pending, false );
		for ( auto* graphic : pending ) {
			if ( !ext::vulkan::hasRenderMode( graphic->descriptor.renderMode, true ) ) continue;
			graphic->update();
			ext::vulkan::adoptGraphic( *graphic );
		}
	}

	// (every mode asked to record again: each before it next draws, slot by slot where it can)
	if ( ext::vulkan::states::rerecord ) { for ( auto& renderMode : renderModes ) if ( renderMode ) renderMode->rerecord = true; ext::vulkan::states::rerecord = false; }
	auto tasks = limen::thread::schedule( settings::invariant::multithreadedRecording );
	for ( auto& renderMode : renderModes ) { if ( !renderMode ) continue;
		// one not drawn now (a shadow map nothing changed for) records again before it is next drawn: what its commands drew may be gone by then
		if ( renderMode->executed && !renderMode->execute ) { if ( ext::vulkan::states::rebuild ) renderMode->rebuild = true; continue; }
		// (`profile counters`: which render modes are rebuilt or re-recorded, and why: the global flag, their own, or a re-record)
		if ( limen::profile::enabled ) {
			if ( ext::vulkan::states::rebuild ) limen::profile::count( FMT_FORMAT( "renderer rebuild (global flag): {}", renderMode->getDisplayName() ).c_str() );
			else if ( renderMode->rebuild ) limen::profile::count( FMT_FORMAT( "renderer rebuild (its own flag): {}", renderMode->getDisplayName() ).c_str() );
			else if ( renderMode->rerecord ) limen::profile::count( FMT_FORMAT( "renderer re-record: {}", renderMode->getDisplayName() ).c_str() );
		}
		if ( ext::vulkan::states::rebuild || renderMode->rebuild ) tasks.queue([renderMode]{
			renderMode->synchronize();
			renderMode->cleanupAllCommands();
			renderMode->bindPipelines();
			renderMode->createCommandBuffers();
		});
		// (one that records slot by slot: each slot as its turn comes, nothing waited for; else all of them after the GPU is done)
		else if ( renderMode->rerecord && renderMode->recordsBySlot() ) { renderMode->stale = ( 1u << ext::vulkan::swapchain.buffers ) - 1; renderMode->rerecord = false; }
		else if ( renderMode->rerecord ) tasks.queue([renderMode]{
			renderMode->synchronize();
			renderMode->cleanupAllCommands();
			renderMode->createCommandBuffers();
		});
	} 

	limen::thread::execute( tasks );

	if ( ext::vulkan::states::rebuild && ext::vulkan::settings::experimental::skipRenderOnRebuild ) ::skip = true;
	
	ext::vulkan::states::rebuild = false;
	ext::vulkan::states::resized = false;
	
//	ext::vulkan::flushCommandBuffers();
//	ext::vulkan::mutex.unlock();
}
void ext::vulkan::render() {
	LIMEN_PROFILE_ZONE("renderer render");
	if ( ext::vulkan::states::lost ) return;
//	ext::vulkan::mutex.lock();
	ext::vulkan::flushCommandBuffers();

	if ( ::skip ) {
		::skip = false;
		return;
	}

	// return;
/*
	if ( ext::vulkan::states::frameSkip ) {
		--ext::vulkan::states::frameSkip;
		ext::vulkan::states::rebuild = true;
		return;
	}
*/
	ext::vulkan::mutex.lock();
	auto transient = std::move(device.transient);
	ext::vulkan::mutex.unlock();

	auto renderModes = ::fetchRenderModes();
	if ( settings::experimental::batchQueueSubmissions ) {
		limen::stl::vector<RenderMode*> auxRenderModes; auxRenderModes.reserve( renderModes.size() );
		limen::stl::vector<RenderMode*> specialRenderModes; specialRenderModes.reserve( renderModes.size() );
		RenderMode* swapchainRenderMode = nullptr;

		for ( auto renderMode : renderModes ) {
			if ( !renderMode || !renderMode->execute || !renderMode->metadata.limiter.execute ) continue;
			if ( renderMode->commandBufferCallbacks.count(RenderMode::EXECUTE_BEGIN) > 0 ) renderMode->commandBufferCallbacks[RenderMode::EXECUTE_BEGIN]( VkCommandBuffer{}, 0 );

			if ( renderMode->getName() == "Swapchain" ) {
				swapchainRenderMode = renderMode;
				specialRenderModes.emplace_back(renderMode);
			} else if ( renderMode->getName() == "" ) {
				specialRenderModes.emplace_back(renderMode);
			}
			else auxRenderModes.emplace_back(renderMode);
		}

		// queue up acquire
		if ( swapchainRenderMode && !static_cast<BaseRenderMode*>(swapchainRenderMode)->_acquire() ) return; // (no image: no frame)

		limen::stl::vector<VkSubmitInfo> submitsGraphics; submitsGraphics.reserve( auxRenderModes.size() );
		limen::stl::vector<VkSubmitInfo> submitsCompute; submitsCompute.reserve( auxRenderModes.size() );
		limen::stl::vector<RenderMode*> modesGraphics, modesCompute; // (each submit's, whose uploads it waits on)

		// stuff we can batch
		for ( auto renderMode : auxRenderModes ) {
			auto submitInfo = renderMode->queue();
			if ( submitInfo.sType != VK_STRUCTURE_TYPE_SUBMIT_INFO ) continue;
			if ( renderMode->metadata.compute ) { submitsCompute.emplace_back(submitInfo); modesCompute.emplace_back(renderMode); }
			else { submitsGraphics.emplace_back(submitInfo); modesGraphics.emplace_back(renderMode); }
			renderMode->executed = true;

			ext::vulkan::setCurrentRenderMode(renderMode);
			if ( renderMode->getType() != "Swapchain" && !ext::vulkan::isShadowCaster( renderMode ) ) {
				limen::scene::render();
			}
			ext::vulkan::setCurrentRenderMode(NULL);
		}

		for ( auto renderMode : specialRenderModes ) {
			if ( renderMode == swapchainRenderMode ) continue;
			ext::vulkan::setCurrentRenderMode(renderMode);
			if ( renderMode->getType() != "Swapchain" && !ext::vulkan::isShadowCaster( renderMode ) ) {
				limen::scene::render();
			}
			ext::vulkan::setCurrentRenderMode(NULL);
		}

		// wait and reset only aux fences with pending work, then submit
		{
			limen::stl::vector<VkFence> fences;
			if ( !submitsCompute.empty() ) fences.emplace_back( ::auxFences.compute[states::currentBuffer] );
			if ( !submitsGraphics.empty() ) fences.emplace_back( ::auxFences.graphics[states::currentBuffer] );
			if ( !fences.empty() ) {
				VK_CHECK_RESULT(vkWaitForFences(device, fences.size(), fences.data(), VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT));
				VK_CHECK_RESULT(vkResetFences(device, fences.size(), fences.data()));
			}
			// (each waits for the uploads since it was queued too: the scene's render between)
			limen::stl::vector<Device::UploadsSubmit*> uploadsCompute, uploadsGraphics;
			for ( auto* mode : modesCompute ) uploadsCompute.emplace_back( &mode->uploads );
			for ( auto* mode : modesGraphics ) uploadsGraphics.emplace_back( &mode->uploads );
			VK_CHECK_RESULT( device.submitFrame( QueueEnum::COMPUTE, submitsCompute.data(), uploadsCompute.data(), submitsCompute.size(), ::auxFences.compute[states::currentBuffer] ) );
			VK_CHECK_RESULT( device.submitFrame( QueueEnum::GRAPHICS, submitsGraphics.data(), uploadsGraphics.data(), submitsGraphics.size(), ::auxFences.graphics[states::currentBuffer] ) );
		}

		// the lighting (the "" render mode) is submitted after the passes it reads (the shadow maps, the voxels), as it is when they are not batched: the order of the list. It was submitted before them, so it read what they drew the frame before.
		for ( auto renderMode : specialRenderModes ) {
			if ( renderMode == swapchainRenderMode ) continue;
			ext::vulkan::setCurrentRenderMode(renderMode);
			renderMode->render();
			ext::vulkan::setCurrentRenderMode(NULL);
		}

		// submit swapchain (record + submit + present) last
		if ( swapchainRenderMode ) {
			ext::vulkan::setCurrentRenderMode(swapchainRenderMode);
		#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
			if ( settings::pipelines::fsr && ext::fsr::initialized ) {
				//ext::fsr::tick();
				ext::fsr::render();
			}
		#endif
			swapchainRenderMode->render();
			ext::vulkan::setCurrentRenderMode(NULL);
		}

		for ( auto renderMode : renderModes ) {
			if ( renderMode->commandBufferCallbacks.count(RenderMode::EXECUTE_END) > 0 ) renderMode->commandBufferCallbacks[RenderMode::EXECUTE_END]( VkCommandBuffer{}, 0 );
		}
	} else {
		for ( auto& renderMode : renderModes ) {
			if ( !renderMode || !renderMode->execute || !renderMode->metadata.limiter.execute ) {
				continue;
			}

		#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
			if ( renderMode->getType() == "Swapchain" && settings::pipelines::fsr && ext::fsr::initialized ) {
				//ext::fsr::tick();
				ext::fsr::render();
			}
		#endif


			ext::vulkan::setCurrentRenderMode(renderMode);
			if ( renderMode->getType() != "Swapchain" && !ext::vulkan::isShadowCaster( renderMode ) ) {
				limen::scene::render();
			}
			renderMode->render();
			ext::vulkan::setCurrentRenderMode(NULL);
	
		}
	}

	#if LIMEN_USE_OPENVR
		if ( ext::openvr::enabled ) {
			ext::openvr::submit();
		}
	#endif
	if ( ext::vulkan::settings::invariant::waitOnRenderEnd ) synchronize();
//	if ( ext::openvr::context ) ext::openvr::postSubmit();

//	ext::vulkan::mutex.unlock();

	// wait on any in-flight transient commands so their staging resources can be destroyed, and return their command buffers to the reusable pool
	for ( auto& [ queueType, commandBuffers ] : transient.commandBuffers ) {
		for ( auto& [ threadId, tuple ] : commandBuffers ) {
			constexpr size_t TOTAL = 64;
			for ( size_t i = 0; i < tuple.fences.size(); i += TOTAL ) {
				size_t count = std::min( tuple.fences.size() - i, TOTAL );
				VK_CHECK_RESULT( vkWaitForFences( device, count, &tuple.fences[i], VK_TRUE, UINT64_MAX ) );
			}
			for ( auto fence : tuple.fences ) device.destroyFence( fence );
			tuple.fences.clear();
			auto& pool = device.reusable.commandBuffers[queueType][threadId];
			for ( auto commandBuffer : tuple.commandBuffers ) {
				device.releaseCheckpoint( commandBuffer );
				pool.emplace( commandBuffer );
			}
			tuple.commandBuffers.clear();
		}
	}

	// what was let go (a buffer grown, a mesh's buffers made again, the uploads' staging) is retired, destroyed once the frames in flight that may
	// still read it are done: at the end of this frame was too soon where the driver queues frames ahead (a fast run of undos lost the device on Windows)
	for ( auto& buffer : transient.buffers ) device.retire( VK_NULL_HANDLE, &buffer );
	transient.buffers.clear();

	for ( auto& texture : transient.textures ) ::retiredTextures.emplace_back( RetiredTexture{ texture, (uint32_t) ext::vulkan::swapchain.buffers + 2 } );
	transient.textures.clear();
	for ( size_t i = 0; i < ::retiredTextures.size(); ) {
		auto& r = ::retiredTextures[i];
		if ( r.frames > 0 ) { --r.frames; ++i; continue; }
		r.texture.destroy(false);
		r = ::retiredTextures.back(); ::retiredTextures.pop_back();
	}

	for ( auto& as : transient.ass ) device.retire( as.handle );
	transient.ass.clear();

	// retired structures, then their memory, once every frame in flight at retirement is done
	{
		ext::vulkan::mutex.lock();
		auto retired = std::move( device.retired );
		device.retired.clear();
		ext::vulkan::mutex.unlock();
		limen::stl::vector<ext::vulkan::Device::Retired> waiting;
		for ( auto& r : retired ) {
			if ( r.frames > 0 ) { --r.frames; waiting.emplace_back( r ); continue; }
			if ( r.handle != VK_NULL_HANDLE ) {
				ext::vulkan::vkDestroyAccelerationStructureKHR(device, r.handle, nullptr);
				VK_UNREGISTER_HANDLE( r.handle );
			}
			r.buffer.destroy(false);
		}
		if ( !waiting.empty() ) {
			ext::vulkan::mutex.lock();
			device.retired.insert( device.retired.end(), waiting.begin(), waiting.end() );
			ext::vulkan::mutex.unlock();
		}
	}
	// (the accumulation starts again for the frame it was asked for: FSR has read it)
	ext::vulkan::states::frameAccumulateReset = false;
}
void ext::vulkan::destroy( bool soft ) {
	soft = false;
	ext::vulkan::flushCommandBuffers();

//	ext::vulkan::mutex.lock();
	synchronize(0b11);
	for ( auto& r : ::retiredTextures ) r.texture.destroy(false); // (nothing is in flight now)
	::retiredTextures.clear();

#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
	if ( settings::pipelines::fsr ) {
		ext::fsr::terminate();
	}
#endif

	auto renderModes = ::fetchRenderModes();
	for ( auto& renderMode : renderModes ) {
		if ( !renderMode || !renderMode->device ) continue;
		renderMode->destroy();
		if ( std::find( ext::vulkan::renderModes.begin(), ext::vulkan::renderModes.end(), renderMode ) != ext::vulkan::renderModes.end() ) {
			delete renderMode;
		}
	}

	ext::vulkan::renderModes.clear();
	renderModesMap.clear();

	Texture2D::empty.destroy();
	Texture3D::empty.destroy();
	TextureCube::empty.destroy();
	Buffer::empty.destroy( false );
	for ( auto& s : ext::vulkan::Sampler::samplers ) s.destroy();
	ext::vulkan::Sampler::samplers.clear(); // (a restart makes its own)

	for ( auto& fence : ::auxFences.graphics ) {
		vkDestroyFence( device, fence, nullptr);
		VK_UNREGISTER_HANDLE( fence );
	}
	for ( auto& fence : ::auxFences.compute ) {
		vkDestroyFence( device, fence, nullptr);
		VK_UNREGISTER_HANDLE( fence );
	}

	ext::vulkan::async::shutdown(); // (the workers do not outlive what they were compiling for)
	ext::vulkan::scratchBuffer.destroy();
	ext::vulkan::Pipeline::destroyShared(); // the graphics' aliased copies never destroy them (USE_SHARED_PIPELINES)
	ext::vulkan::textureTable().destroy(); // (after the pipelines that have its layout)

	if ( soft ) return;

	swapchain.destroy();
	device.destroy();

	ext::vulkan::allocator = {};
	ext::vulkan::swapchain = {};
	ext::vulkan::device = {};
//	ext::vulkan::mutex.unlock();

	// check for any leaked resources
	if ( ext::vulkan::settings::validation::checkpoints ) {
		LIMEN_MSG_DEBUG_IN(Memory, "Leaked resources:");

		auto report = [&]<typename T>() {
			for ( auto& resource : ext::vulkan::Resource<T>::handles ) {
				LIMEN_MSG_DEBUG_IN(Memory, "Orphaned resource: {}: {} (owned by: {})", TYPE_NAME(T), (void*) resource.handle, resource.id );
			}
		};
		report.template operator()<VkBuffer_T*>();
		report.template operator()<VmaAllocator_T*>();
		report.template operator()<VkInstance_T*>();
		report.template operator()<VkSurfaceKHR_T*>();
		report.template operator()<VkDevice_T*>();
		report.template operator()<VkPipelineCache_T*>();
		report.template operator()<VkCommandBuffer_T*>();
		report.template operator()<VkCommandPool_T*>();
		report.template operator()<VkFence_T*>();
		report.template operator()<VkAccelerationStructureKHR_T*>();
		report.template operator()<VkQueryPool_T*>();
		report.template operator()<VkDescriptorSetLayout_T*>();
		report.template operator()<VkPipeline_T*>();
		report.template operator()<VkPipelineLayout_T*>();
		report.template operator()<VkDescriptorPool_T*>();
		report.template operator()<VkSemaphore_T*>();
		report.template operator()<VkImage_T*>();
		report.template operator()<VkFramebuffer_T*>();
		report.template operator()<VkRenderPass_T*>();
		report.template operator()<VkImageView_T*>();
		report.template operator()<VkShaderModule_T*>();
		report.template operator()<VkSwapchainKHR_T*>();
		report.template operator()<VkSampler_T*>();
	}
}
void ext::vulkan::synchronize( uint8_t flag ) {
	if ( flag & 0b01 ) {
		for ( auto& renderMode : renderModes ) {
			if ( !renderMode ) continue;
			if ( !renderMode->execute ) continue;
			renderMode->synchronize();
		}
	}
	if ( flag & 0b10 )
		vkDeviceWaitIdle( device );
}
void ext::vulkan::synchronizeBatched() {
	limen::stl::vector<VkFence> fences;
	for ( auto& fence : ::auxFences.graphics ) if ( fence ) fences.emplace_back( fence );
	for ( auto& fence : ::auxFences.compute ) if ( fence ) fences.emplace_back( fence );
	if ( fences.empty() ) return;
	VK_CHECK_RESULT(vkWaitForFences( device, fences.size(), fences.data(), VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT ));
}
void ext::vulkan::flushCommandBuffers() {
	// cleanup in-flight commands
	ext::vulkan::mutex.lock();
	auto& transientCommandBuffers = device.transient.commandBuffers;
	ext::vulkan::mutex.unlock();

	for (auto& [queueType, commandBuffers] : transientCommandBuffers) {
	std::erase_if(commandBuffers, [&](auto& entry) {
		auto& [ threadId, tuple ] = entry;

		constexpr size_t TOTAL = 64;
		for ( size_t i = 0; i < tuple.fences.size(); i += TOTAL ) {
			size_t count = std::min(tuple.fences.size() - i, TOTAL);
			if ( vkWaitForFences(device, count, &tuple.fences[i], VK_TRUE, 0) == VK_TIMEOUT ) return false;
		}

		for ( auto fence : tuple.fences ) device.destroyFence(fence);
		auto& pool = device.reusable.commandBuffers[queueType][threadId];
		for ( auto commandBuffer : tuple.commandBuffers ) {
			device.releaseCheckpoint( commandBuffer );
			pool.emplace(commandBuffer);
		}
		return true;
	});
}
}

limen::stl::string ext::vulkan::allocatorStats() {
	char* statsString = nullptr;
	vmaBuildStatsString(ext::vulkan::allocator, &statsString, true);
	limen::stl::string result = statsString;
	vmaFreeStatsString(ext::vulkan::allocator, statsString);
	return result;
}

ext::vulkan::enums::Format::type_t ext::vulkan::formatFromString( const limen::stl::string& string ) {
	limen::stl::unordered_map<limen::stl::string,ext::vulkan::enums::Format::type_t> table = {
		{ "UNDEFINED", ext::vulkan::enums::Format::UNDEFINED },
		{ "R4G4_UNORM_PACK8", ext::vulkan::enums::Format::R4G4_UNORM_PACK8 },
		{ "R4G4B4A4_UNORM_PACK16", ext::vulkan::enums::Format::R4G4B4A4_UNORM_PACK16 },
		{ "B4G4R4A4_UNORM_PACK16", ext::vulkan::enums::Format::B4G4R4A4_UNORM_PACK16 },
		{ "R5G6B5_UNORM_PACK16", ext::vulkan::enums::Format::R5G6B5_UNORM_PACK16 },
		{ "B5G6R5_UNORM_PACK16", ext::vulkan::enums::Format::B5G6R5_UNORM_PACK16 },
		{ "R5G5B5A1_UNORM_PACK16", ext::vulkan::enums::Format::R5G5B5A1_UNORM_PACK16 },
		{ "B5G5R5A1_UNORM_PACK16", ext::vulkan::enums::Format::B5G5R5A1_UNORM_PACK16 },
		{ "A1R5G5B5_UNORM_PACK16", ext::vulkan::enums::Format::A1R5G5B5_UNORM_PACK16 },
		{ "R8_UNORM", ext::vulkan::enums::Format::R8_UNORM },
		{ "R8_SNORM", ext::vulkan::enums::Format::R8_SNORM },
		{ "R8_USCALED", ext::vulkan::enums::Format::R8_USCALED },
		{ "R8_SSCALED", ext::vulkan::enums::Format::R8_SSCALED },
		{ "R8_UINT", ext::vulkan::enums::Format::R8_UINT },
		{ "R8_SINT", ext::vulkan::enums::Format::R8_SINT },
		{ "R8_SRGB", ext::vulkan::enums::Format::R8_SRGB },
		{ "R8G8_UNORM", ext::vulkan::enums::Format::R8G8_UNORM },
		{ "R8G8_SNORM", ext::vulkan::enums::Format::R8G8_SNORM },
		{ "R8G8_USCALED", ext::vulkan::enums::Format::R8G8_USCALED },
		{ "R8G8_SSCALED", ext::vulkan::enums::Format::R8G8_SSCALED },
		{ "R8G8_UINT", ext::vulkan::enums::Format::R8G8_UINT },
		{ "R8G8_SINT", ext::vulkan::enums::Format::R8G8_SINT },
		{ "R8G8_SRGB", ext::vulkan::enums::Format::R8G8_SRGB },
		{ "R8G8B8_UNORM", ext::vulkan::enums::Format::R8G8B8_UNORM },
		{ "R8G8B8_SNORM", ext::vulkan::enums::Format::R8G8B8_SNORM },
		{ "R8G8B8_USCALED", ext::vulkan::enums::Format::R8G8B8_USCALED },
		{ "R8G8B8_SSCALED", ext::vulkan::enums::Format::R8G8B8_SSCALED },
		{ "R8G8B8_UINT", ext::vulkan::enums::Format::R8G8B8_UINT },
		{ "R8G8B8_SINT", ext::vulkan::enums::Format::R8G8B8_SINT },
		{ "R8G8B8_SRGB", ext::vulkan::enums::Format::R8G8B8_SRGB },
		{ "B8G8R8_UNORM", ext::vulkan::enums::Format::B8G8R8_UNORM },
		{ "B8G8R8_SNORM", ext::vulkan::enums::Format::B8G8R8_SNORM },
		{ "B8G8R8_USCALED", ext::vulkan::enums::Format::B8G8R8_USCALED },
		{ "B8G8R8_SSCALED", ext::vulkan::enums::Format::B8G8R8_SSCALED },
		{ "B8G8R8_UINT", ext::vulkan::enums::Format::B8G8R8_UINT },
		{ "B8G8R8_SINT", ext::vulkan::enums::Format::B8G8R8_SINT },
		{ "B8G8R8_SRGB", ext::vulkan::enums::Format::B8G8R8_SRGB },
		{ "R8G8B8A8_UNORM", ext::vulkan::enums::Format::R8G8B8A8_UNORM },
		{ "R8G8B8A8_SNORM", ext::vulkan::enums::Format::R8G8B8A8_SNORM },
		{ "R8G8B8A8_USCALED", ext::vulkan::enums::Format::R8G8B8A8_USCALED },
		{ "R8G8B8A8_SSCALED", ext::vulkan::enums::Format::R8G8B8A8_SSCALED },
		{ "R8G8B8A8_UINT", ext::vulkan::enums::Format::R8G8B8A8_UINT },
		{ "R8G8B8A8_SINT", ext::vulkan::enums::Format::R8G8B8A8_SINT },
		{ "R8G8B8A8_SRGB", ext::vulkan::enums::Format::R8G8B8A8_SRGB },
		{ "B8G8R8A8_UNORM", ext::vulkan::enums::Format::B8G8R8A8_UNORM },
		{ "B8G8R8A8_SNORM", ext::vulkan::enums::Format::B8G8R8A8_SNORM },
		{ "B8G8R8A8_USCALED", ext::vulkan::enums::Format::B8G8R8A8_USCALED },
		{ "B8G8R8A8_SSCALED", ext::vulkan::enums::Format::B8G8R8A8_SSCALED },
		{ "B8G8R8A8_UINT", ext::vulkan::enums::Format::B8G8R8A8_UINT },
		{ "B8G8R8A8_SINT", ext::vulkan::enums::Format::B8G8R8A8_SINT },
		{ "B8G8R8A8_SRGB", ext::vulkan::enums::Format::B8G8R8A8_SRGB },
		{ "A8B8G8R8_UNORM_PACK32", ext::vulkan::enums::Format::A8B8G8R8_UNORM_PACK32 },
		{ "A8B8G8R8_SNORM_PACK32", ext::vulkan::enums::Format::A8B8G8R8_SNORM_PACK32 },
		{ "A8B8G8R8_USCALED_PACK32", ext::vulkan::enums::Format::A8B8G8R8_USCALED_PACK32 },
		{ "A8B8G8R8_SSCALED_PACK32", ext::vulkan::enums::Format::A8B8G8R8_SSCALED_PACK32 },
		{ "A8B8G8R8_UINT_PACK32", ext::vulkan::enums::Format::A8B8G8R8_UINT_PACK32 },
		{ "A8B8G8R8_SINT_PACK32", ext::vulkan::enums::Format::A8B8G8R8_SINT_PACK32 },
		{ "A8B8G8R8_SRGB_PACK32", ext::vulkan::enums::Format::A8B8G8R8_SRGB_PACK32 },
		{ "A2R10G10B10_UNORM_PACK32", ext::vulkan::enums::Format::A2R10G10B10_UNORM_PACK32 },
		{ "A2R10G10B10_SNORM_PACK32", ext::vulkan::enums::Format::A2R10G10B10_SNORM_PACK32 },
		{ "A2R10G10B10_USCALED_PACK32", ext::vulkan::enums::Format::A2R10G10B10_USCALED_PACK32 },
		{ "A2R10G10B10_SSCALED_PACK32", ext::vulkan::enums::Format::A2R10G10B10_SSCALED_PACK32 },
		{ "A2R10G10B10_UINT_PACK32", ext::vulkan::enums::Format::A2R10G10B10_UINT_PACK32 },
		{ "A2R10G10B10_SINT_PACK32", ext::vulkan::enums::Format::A2R10G10B10_SINT_PACK32 },
		{ "A2B10G10R10_UNORM_PACK32", ext::vulkan::enums::Format::A2B10G10R10_UNORM_PACK32 },
		{ "A2B10G10R10_SNORM_PACK32", ext::vulkan::enums::Format::A2B10G10R10_SNORM_PACK32 },
		{ "A2B10G10R10_USCALED_PACK32", ext::vulkan::enums::Format::A2B10G10R10_USCALED_PACK32 },
		{ "A2B10G10R10_SSCALED_PACK32", ext::vulkan::enums::Format::A2B10G10R10_SSCALED_PACK32 },
		{ "A2B10G10R10_UINT_PACK32", ext::vulkan::enums::Format::A2B10G10R10_UINT_PACK32 },
		{ "A2B10G10R10_SINT_PACK32", ext::vulkan::enums::Format::A2B10G10R10_SINT_PACK32 },
		{ "R16_UNORM", ext::vulkan::enums::Format::R16_UNORM },
		{ "R16_SNORM", ext::vulkan::enums::Format::R16_SNORM },
		{ "R16_USCALED", ext::vulkan::enums::Format::R16_USCALED },
		{ "R16_SSCALED", ext::vulkan::enums::Format::R16_SSCALED },
		{ "R16_UINT", ext::vulkan::enums::Format::R16_UINT },
		{ "R16_SINT", ext::vulkan::enums::Format::R16_SINT },
		{ "R16_SFLOAT", ext::vulkan::enums::Format::R16_SFLOAT },
		{ "R16G16_UNORM", ext::vulkan::enums::Format::R16G16_UNORM },
		{ "R16G16_SNORM", ext::vulkan::enums::Format::R16G16_SNORM },
		{ "R16G16_USCALED", ext::vulkan::enums::Format::R16G16_USCALED },
		{ "R16G16_SSCALED", ext::vulkan::enums::Format::R16G16_SSCALED },
		{ "R16G16_UINT", ext::vulkan::enums::Format::R16G16_UINT },
		{ "R16G16_SINT", ext::vulkan::enums::Format::R16G16_SINT },
		{ "R16G16_SFLOAT", ext::vulkan::enums::Format::R16G16_SFLOAT },
		{ "R16G16B16_UNORM", ext::vulkan::enums::Format::R16G16B16_UNORM },
		{ "R16G16B16_SNORM", ext::vulkan::enums::Format::R16G16B16_SNORM },
		{ "R16G16B16_USCALED", ext::vulkan::enums::Format::R16G16B16_USCALED },
		{ "R16G16B16_SSCALED", ext::vulkan::enums::Format::R16G16B16_SSCALED },
		{ "R16G16B16_UINT", ext::vulkan::enums::Format::R16G16B16_UINT },
		{ "R16G16B16_SINT", ext::vulkan::enums::Format::R16G16B16_SINT },
		{ "R16G16B16_SFLOAT", ext::vulkan::enums::Format::R16G16B16_SFLOAT },
		{ "R16G16B16A16_UNORM", ext::vulkan::enums::Format::R16G16B16A16_UNORM },
		{ "R16G16B16A16_SNORM", ext::vulkan::enums::Format::R16G16B16A16_SNORM },
		{ "R16G16B16A16_USCALED", ext::vulkan::enums::Format::R16G16B16A16_USCALED },
		{ "R16G16B16A16_SSCALED", ext::vulkan::enums::Format::R16G16B16A16_SSCALED },
		{ "R16G16B16A16_UINT", ext::vulkan::enums::Format::R16G16B16A16_UINT },
		{ "R16G16B16A16_SINT", ext::vulkan::enums::Format::R16G16B16A16_SINT },
		{ "R16G16B16A16_SFLOAT", ext::vulkan::enums::Format::R16G16B16A16_SFLOAT },
		{ "R32_UINT", ext::vulkan::enums::Format::R32_UINT },
		{ "R32_SINT", ext::vulkan::enums::Format::R32_SINT },
		{ "R32_SFLOAT", ext::vulkan::enums::Format::R32_SFLOAT },
		{ "R32G32_UINT", ext::vulkan::enums::Format::R32G32_UINT },
		{ "R32G32_SINT", ext::vulkan::enums::Format::R32G32_SINT },
		{ "R32G32_SFLOAT", ext::vulkan::enums::Format::R32G32_SFLOAT },
		{ "R32G32B32_UINT", ext::vulkan::enums::Format::R32G32B32_UINT },
		{ "R32G32B32_SINT", ext::vulkan::enums::Format::R32G32B32_SINT },
		{ "R32G32B32_SFLOAT", ext::vulkan::enums::Format::R32G32B32_SFLOAT },
		{ "R32G32B32A32_UINT", ext::vulkan::enums::Format::R32G32B32A32_UINT },
		{ "R32G32B32A32_SINT", ext::vulkan::enums::Format::R32G32B32A32_SINT },
		{ "R32G32B32A32_SFLOAT", ext::vulkan::enums::Format::R32G32B32A32_SFLOAT },
		{ "R64_UINT", ext::vulkan::enums::Format::R64_UINT },
		{ "R64_SINT", ext::vulkan::enums::Format::R64_SINT },
		{ "R64_SFLOAT", ext::vulkan::enums::Format::R64_SFLOAT },
		{ "R64G64_UINT", ext::vulkan::enums::Format::R64G64_UINT },
		{ "R64G64_SINT", ext::vulkan::enums::Format::R64G64_SINT },
		{ "R64G64_SFLOAT", ext::vulkan::enums::Format::R64G64_SFLOAT },
		{ "R64G64B64_UINT", ext::vulkan::enums::Format::R64G64B64_UINT },
		{ "R64G64B64_SINT", ext::vulkan::enums::Format::R64G64B64_SINT },
		{ "R64G64B64_SFLOAT", ext::vulkan::enums::Format::R64G64B64_SFLOAT },
		{ "R64G64B64A64_UINT", ext::vulkan::enums::Format::R64G64B64A64_UINT },
		{ "R64G64B64A64_SINT", ext::vulkan::enums::Format::R64G64B64A64_SINT },
		{ "R64G64B64A64_SFLOAT", ext::vulkan::enums::Format::R64G64B64A64_SFLOAT },
		{ "B10G11R11_UFLOAT_PACK32", ext::vulkan::enums::Format::B10G11R11_UFLOAT_PACK32 },
		{ "E5B9G9R9_UFLOAT_PACK32", ext::vulkan::enums::Format::E5B9G9R9_UFLOAT_PACK32 },
		{ "D16_UNORM", ext::vulkan::enums::Format::D16_UNORM },
		{ "X8_D24_UNORM_PACK32", ext::vulkan::enums::Format::X8_D24_UNORM_PACK32 },
		{ "D32_SFLOAT", ext::vulkan::enums::Format::D32_SFLOAT },
		{ "S8_UINT", ext::vulkan::enums::Format::S8_UINT },
		{ "D16_UNORM_S8_UINT", ext::vulkan::enums::Format::D16_UNORM_S8_UINT },
		{ "D24_UNORM_S8_UINT", ext::vulkan::enums::Format::D24_UNORM_S8_UINT },
		{ "D32_SFLOAT_S8_UINT", ext::vulkan::enums::Format::D32_SFLOAT_S8_UINT },
		{ "BC1_RGB_UNORM_BLOCK", ext::vulkan::enums::Format::BC1_RGB_UNORM_BLOCK },
		{ "BC1_RGB_SRGB_BLOCK", ext::vulkan::enums::Format::BC1_RGB_SRGB_BLOCK },
		{ "BC1_RGBA_UNORM_BLOCK", ext::vulkan::enums::Format::BC1_RGBA_UNORM_BLOCK },
		{ "BC1_RGBA_SRGB_BLOCK", ext::vulkan::enums::Format::BC1_RGBA_SRGB_BLOCK },
		{ "BC2_UNORM_BLOCK", ext::vulkan::enums::Format::BC2_UNORM_BLOCK },
		{ "BC2_SRGB_BLOCK", ext::vulkan::enums::Format::BC2_SRGB_BLOCK },
		{ "BC3_UNORM_BLOCK", ext::vulkan::enums::Format::BC3_UNORM_BLOCK },
		{ "BC3_SRGB_BLOCK", ext::vulkan::enums::Format::BC3_SRGB_BLOCK },
		{ "BC4_UNORM_BLOCK", ext::vulkan::enums::Format::BC4_UNORM_BLOCK },
		{ "BC4_SNORM_BLOCK", ext::vulkan::enums::Format::BC4_SNORM_BLOCK },
		{ "BC5_UNORM_BLOCK", ext::vulkan::enums::Format::BC5_UNORM_BLOCK },
		{ "BC5_SNORM_BLOCK", ext::vulkan::enums::Format::BC5_SNORM_BLOCK },
		{ "BC6H_UFLOAT_BLOCK", ext::vulkan::enums::Format::BC6H_UFLOAT_BLOCK },
		{ "BC6H_SFLOAT_BLOCK", ext::vulkan::enums::Format::BC6H_SFLOAT_BLOCK },
		{ "BC7_UNORM_BLOCK", ext::vulkan::enums::Format::BC7_UNORM_BLOCK },
		{ "BC7_SRGB_BLOCK", ext::vulkan::enums::Format::BC7_SRGB_BLOCK },
		{ "ETC2_R8G8B8_UNORM_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8_UNORM_BLOCK },
		{ "ETC2_R8G8B8_SRGB_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8_SRGB_BLOCK },
		{ "ETC2_R8G8B8A1_UNORM_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8A1_UNORM_BLOCK },
		{ "ETC2_R8G8B8A1_SRGB_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8A1_SRGB_BLOCK },
		{ "ETC2_R8G8B8A8_UNORM_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8A8_UNORM_BLOCK },
		{ "ETC2_R8G8B8A8_SRGB_BLOCK", ext::vulkan::enums::Format::ETC2_R8G8B8A8_SRGB_BLOCK },
		{ "EAC_R11_UNORM_BLOCK", ext::vulkan::enums::Format::EAC_R11_UNORM_BLOCK },
		{ "EAC_R11_SNORM_BLOCK", ext::vulkan::enums::Format::EAC_R11_SNORM_BLOCK },
		{ "EAC_R11G11_UNORM_BLOCK", ext::vulkan::enums::Format::EAC_R11G11_UNORM_BLOCK },
		{ "EAC_R11G11_SNORM_BLOCK", ext::vulkan::enums::Format::EAC_R11G11_SNORM_BLOCK },
		{ "ASTC_4x4_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_4x4_UNORM_BLOCK },
		{ "ASTC_4x4_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_4x4_SRGB_BLOCK },
		{ "ASTC_5x4_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_5x4_UNORM_BLOCK },
		{ "ASTC_5x4_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_5x4_SRGB_BLOCK },
		{ "ASTC_5x5_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_5x5_UNORM_BLOCK },
		{ "ASTC_5x5_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_5x5_SRGB_BLOCK },
		{ "ASTC_6x5_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_6x5_UNORM_BLOCK },
		{ "ASTC_6x5_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_6x5_SRGB_BLOCK },
		{ "ASTC_6x6_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_6x6_UNORM_BLOCK },
		{ "ASTC_6x6_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_6x6_SRGB_BLOCK },
		{ "ASTC_8x5_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_8x5_UNORM_BLOCK },
		{ "ASTC_8x5_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_8x5_SRGB_BLOCK },
		{ "ASTC_8x6_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_8x6_UNORM_BLOCK },
		{ "ASTC_8x6_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_8x6_SRGB_BLOCK },
		{ "ASTC_8x8_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_8x8_UNORM_BLOCK },
		{ "ASTC_8x8_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_8x8_SRGB_BLOCK },
		{ "ASTC_10x5_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_10x5_UNORM_BLOCK },
		{ "ASTC_10x5_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_10x5_SRGB_BLOCK },
		{ "ASTC_10x6_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_10x6_UNORM_BLOCK },
		{ "ASTC_10x6_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_10x6_SRGB_BLOCK },
		{ "ASTC_10x8_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_10x8_UNORM_BLOCK },
		{ "ASTC_10x8_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_10x8_SRGB_BLOCK },
		{ "ASTC_10x10_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_10x10_UNORM_BLOCK },
		{ "ASTC_10x10_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_10x10_SRGB_BLOCK },
		{ "ASTC_12x10_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_12x10_UNORM_BLOCK },
		{ "ASTC_12x10_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_12x10_SRGB_BLOCK },
		{ "ASTC_12x12_UNORM_BLOCK", ext::vulkan::enums::Format::ASTC_12x12_UNORM_BLOCK },
		{ "ASTC_12x12_SRGB_BLOCK", ext::vulkan::enums::Format::ASTC_12x12_SRGB_BLOCK },
/*
		{ "G8B8G8R8_422_UNORM", ext::vulkan::enums::Format::G8B8G8R8_422_UNORM },
		{ "B8G8R8G8_422_UNORM", ext::vulkan::enums::Format::B8G8R8G8_422_UNORM },
		{ "G8_B8_R8_3PLANE_420_UNORM", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_420_UNORM },
		{ "G8_B8R8_2PLANE_420_UNORM", ext::vulkan::enums::Format::G8_B8R8_2PLANE_420_UNORM },
		{ "G8_B8_R8_3PLANE_422_UNORM", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_422_UNORM },
		{ "G8_B8R8_2PLANE_422_UNORM", ext::vulkan::enums::Format::G8_B8R8_2PLANE_422_UNORM },
		{ "G8_B8_R8_3PLANE_444_UNORM", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_444_UNORM },
		{ "R10X6_UNORM_PACK16", ext::vulkan::enums::Format::R10X6_UNORM_PACK16 },
		{ "R10X6G10X6_UNORM_2PACK16", ext::vulkan::enums::Format::R10X6G10X6_UNORM_2PACK16 },
		{ "R10X6G10X6B10X6A10X6_UNORM_4PACK16", ext::vulkan::enums::Format::R10X6G10X6B10X6A10X6_UNORM_4PACK16 },
		{ "G10X6B10X6G10X6R10X6_422_UNORM_4PACK16", ext::vulkan::enums::Format::G10X6B10X6G10X6R10X6_422_UNORM_4PACK16 },
		{ "B10X6G10X6R10X6G10X6_422_UNORM_4PACK16", ext::vulkan::enums::Format::B10X6G10X6R10X6G10X6_422_UNORM_4PACK16 },
		{ "G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16 },
		{ "G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16", ext::vulkan::enums::Format::G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16 },
		{ "G10X6_B10X6_R10X6_3PLANE_422_UNORM_3PACK16", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_422_UNORM_3PACK16 },
		{ "G10X6_B10X6R10X6_2PLANE_422_UNORM_3PACK16", ext::vulkan::enums::Format::G10X6_B10X6R10X6_2PLANE_422_UNORM_3PACK16 },
		{ "G10X6_B10X6_R10X6_3PLANE_444_UNORM_3PACK16", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_444_UNORM_3PACK16 },
		{ "R12X4_UNORM_PACK16", ext::vulkan::enums::Format::R12X4_UNORM_PACK16 },
		{ "R12X4G12X4_UNORM_2PACK16", ext::vulkan::enums::Format::R12X4G12X4_UNORM_2PACK16 },
		{ "R12X4G12X4B12X4A12X4_UNORM_4PACK16", ext::vulkan::enums::Format::R12X4G12X4B12X4A12X4_UNORM_4PACK16 },
		{ "G12X4B12X4G12X4R12X4_422_UNORM_4PACK16", ext::vulkan::enums::Format::G12X4B12X4G12X4R12X4_422_UNORM_4PACK16 },
		{ "B12X4G12X4R12X4G12X4_422_UNORM_4PACK16", ext::vulkan::enums::Format::B12X4G12X4R12X4G12X4_422_UNORM_4PACK16 },
		{ "G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16 },
		{ "G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16", ext::vulkan::enums::Format::G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16 },
		{ "G12X4_B12X4_R12X4_3PLANE_422_UNORM_3PACK16", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_422_UNORM_3PACK16 },
		{ "G12X4_B12X4R12X4_2PLANE_422_UNORM_3PACK16", ext::vulkan::enums::Format::G12X4_B12X4R12X4_2PLANE_422_UNORM_3PACK16 },
		{ "G12X4_B12X4_R12X4_3PLANE_444_UNORM_3PACK16", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_444_UNORM_3PACK16 },
		{ "G16B16G16R16_422_UNORM", ext::vulkan::enums::Format::G16B16G16R16_422_UNORM },
		{ "B16G16R16G16_422_UNORM", ext::vulkan::enums::Format::B16G16R16G16_422_UNORM },
		{ "G16_B16_R16_3PLANE_420_UNORM", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_420_UNORM },
		{ "G16_B16R16_2PLANE_420_UNORM", ext::vulkan::enums::Format::G16_B16R16_2PLANE_420_UNORM },
		{ "G16_B16_R16_3PLANE_422_UNORM", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_422_UNORM },
		{ "G16_B16R16_2PLANE_422_UNORM", ext::vulkan::enums::Format::G16_B16R16_2PLANE_422_UNORM },
		{ "G16_B16_R16_3PLANE_444_UNORM", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_444_UNORM },
		{ "PVRTC1_2BPP_UNORM_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC1_2BPP_UNORM_BLOCK_IMG },
		{ "PVRTC1_4BPP_UNORM_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC1_4BPP_UNORM_BLOCK_IMG },
		{ "PVRTC2_2BPP_UNORM_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC2_2BPP_UNORM_BLOCK_IMG },
		{ "PVRTC2_4BPP_UNORM_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC2_4BPP_UNORM_BLOCK_IMG },
		{ "PVRTC1_2BPP_SRGB_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC1_2BPP_SRGB_BLOCK_IMG },
		{ "PVRTC1_4BPP_SRGB_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC1_4BPP_SRGB_BLOCK_IMG },
		{ "PVRTC2_2BPP_SRGB_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC2_2BPP_SRGB_BLOCK_IMG },
		{ "PVRTC2_4BPP_SRGB_BLOCK_IMG", ext::vulkan::enums::Format::PVRTC2_4BPP_SRGB_BLOCK_IMG },
		{ "ASTC_4x4_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_4x4_SFLOAT_BLOCK_EXT },
		{ "ASTC_5x4_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_5x4_SFLOAT_BLOCK_EXT },
		{ "ASTC_5x5_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_5x5_SFLOAT_BLOCK_EXT },
		{ "ASTC_6x5_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_6x5_SFLOAT_BLOCK_EXT },
		{ "ASTC_6x6_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_6x6_SFLOAT_BLOCK_EXT },
		{ "ASTC_8x5_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_8x5_SFLOAT_BLOCK_EXT },
		{ "ASTC_8x6_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_8x6_SFLOAT_BLOCK_EXT },
		{ "ASTC_8x8_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_8x8_SFLOAT_BLOCK_EXT },
		{ "ASTC_10x5_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_10x5_SFLOAT_BLOCK_EXT },
		{ "ASTC_10x6_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_10x6_SFLOAT_BLOCK_EXT },
		{ "ASTC_10x8_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_10x8_SFLOAT_BLOCK_EXT },
		{ "ASTC_10x10_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_10x10_SFLOAT_BLOCK_EXT },
		{ "ASTC_12x10_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_12x10_SFLOAT_BLOCK_EXT },
		{ "ASTC_12x12_SFLOAT_BLOCK_EXT", ext::vulkan::enums::Format::ASTC_12x12_SFLOAT_BLOCK_EXT },
		{ "A4R4G4B4_UNORM_PACK16_EXT", ext::vulkan::enums::Format::A4R4G4B4_UNORM_PACK16_EXT },
		{ "A4B4G4R4_UNORM_PACK16_EXT", ext::vulkan::enums::Format::A4B4G4R4_UNORM_PACK16_EXT },
		{ "G8B8G8R8_422_UNORM_KHR", ext::vulkan::enums::Format::G8B8G8R8_422_UNORM_KHR },
		{ "B8G8R8G8_422_UNORM_KHR", ext::vulkan::enums::Format::B8G8R8G8_422_UNORM_KHR },
		{ "G8_B8_R8_3PLANE_420_UNORM_KHR", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_420_UNORM_KHR },
		{ "G8_B8R8_2PLANE_420_UNORM_KHR", ext::vulkan::enums::Format::G8_B8R8_2PLANE_420_UNORM_KHR },
		{ "G8_B8_R8_3PLANE_422_UNORM_KHR", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_422_UNORM_KHR },
		{ "G8_B8R8_2PLANE_422_UNORM_KHR", ext::vulkan::enums::Format::G8_B8R8_2PLANE_422_UNORM_KHR },
		{ "G8_B8_R8_3PLANE_444_UNORM_KHR", ext::vulkan::enums::Format::G8_B8_R8_3PLANE_444_UNORM_KHR },
		{ "R10X6_UNORM_PACK16_KHR", ext::vulkan::enums::Format::R10X6_UNORM_PACK16_KHR },
		{ "R10X6G10X6_UNORM_2PACK16_KHR", ext::vulkan::enums::Format::R10X6G10X6_UNORM_2PACK16_KHR },
		{ "R10X6G10X6B10X6A10X6_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::R10X6G10X6B10X6A10X6_UNORM_4PACK16_KHR },
		{ "G10X6B10X6G10X6R10X6_422_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::G10X6B10X6G10X6R10X6_422_UNORM_4PACK16_KHR },
		{ "B10X6G10X6R10X6G10X6_422_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::B10X6G10X6R10X6G10X6_422_UNORM_4PACK16_KHR },
		{ "G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16_KHR },
		{ "G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16_KHR },
		{ "G10X6_B10X6_R10X6_3PLANE_422_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_422_UNORM_3PACK16_KHR },
		{ "G10X6_B10X6R10X6_2PLANE_422_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G10X6_B10X6R10X6_2PLANE_422_UNORM_3PACK16_KHR },
		{ "G10X6_B10X6_R10X6_3PLANE_444_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G10X6_B10X6_R10X6_3PLANE_444_UNORM_3PACK16_KHR },
		{ "R12X4_UNORM_PACK16_KHR", ext::vulkan::enums::Format::R12X4_UNORM_PACK16_KHR },
		{ "R12X4G12X4_UNORM_2PACK16_KHR", ext::vulkan::enums::Format::R12X4G12X4_UNORM_2PACK16_KHR },
		{ "R12X4G12X4B12X4A12X4_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::R12X4G12X4B12X4A12X4_UNORM_4PACK16_KHR },
		{ "G12X4B12X4G12X4R12X4_422_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::G12X4B12X4G12X4R12X4_422_UNORM_4PACK16_KHR },
		{ "B12X4G12X4R12X4G12X4_422_UNORM_4PACK16_KHR", ext::vulkan::enums::Format::B12X4G12X4R12X4G12X4_422_UNORM_4PACK16_KHR },
		{ "G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16_KHR },
		{ "G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16_KHR },
		{ "G12X4_B12X4_R12X4_3PLANE_422_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_422_UNORM_3PACK16_KHR },
		{ "G12X4_B12X4R12X4_2PLANE_422_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G12X4_B12X4R12X4_2PLANE_422_UNORM_3PACK16_KHR },
		{ "G12X4_B12X4_R12X4_3PLANE_444_UNORM_3PACK16_KHR", ext::vulkan::enums::Format::G12X4_B12X4_R12X4_3PLANE_444_UNORM_3PACK16_KHR },
		{ "G16B16G16R16_422_UNORM_KHR", ext::vulkan::enums::Format::G16B16G16R16_422_UNORM_KHR },
		{ "B16G16R16G16_422_UNORM_KHR", ext::vulkan::enums::Format::B16G16R16G16_422_UNORM_KHR },
		{ "G16_B16_R16_3PLANE_420_UNORM_KHR", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_420_UNORM_KHR },
		{ "G16_B16R16_2PLANE_420_UNORM_KHR", ext::vulkan::enums::Format::G16_B16R16_2PLANE_420_UNORM_KHR },
		{ "G16_B16_R16_3PLANE_422_UNORM_KHR", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_422_UNORM_KHR },
		{ "G16_B16R16_2PLANE_422_UNORM_KHR", ext::vulkan::enums::Format::G16_B16R16_2PLANE_422_UNORM_KHR },
		{ "G16_B16_R16_3PLANE_444_UNORM_KHR", ext::vulkan::enums::Format::G16_B16_R16_3PLANE_444_UNORM_KHR },
*/
	};
	return table[string];
}

LIMEN_API ext::vulkan::Configuration ext::vulkan::configuration;

const limen::property::Table& ext::vulkan::Configuration::properties() {
	using Self = ext::vulkan::Configuration;
	using limen::settings::MENU;
	using limen::settings::RENDERER_AGAIN;
	const auto json = []( const char* text ) { ext::json::Value value; ext::json::decode( value, limen::stl::string( text ) ); return value; };
	static const auto table = limen::property::table<Self>( "vulkan", {
		LIMEN_PROPERTY( version, "version", "Vulkan version (a key of versions)" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( gpu, "gpu", "device ID; auto = best match" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( timeout, "timeout", "GPU wait timeout, seconds; 0 = forever" ).min( 0 ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( validation.enabled, "validation.enabled", "validation layer" ).among( json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( validation.messages, "validation.messages", "print validation messages" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( validation.checkpoints, "validation.checkpoints", "command buffer checkpoints (device-lost info)" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( validation.filters, "validation.filters", "validation message IDs to hide" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( framebuffer.msaa, "framebuffer.msaa", "MSAA samples" ).among( json( "[1,2,4,8]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( framebuffer.size, "framebuffer.size", "render size: window scale or [ w, h, filter ]" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( experimental.rebuildOnTickBegin, "experimental.rebuild on tick begin", "rebuild command buffers each tick" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( experimental.batchQueueSubmissions, "experimental.batch queue submissions", "batch a frame's submissions" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( experimental.memoryBudget, "experimental.memory budget", "memory budget extension" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( experimental.registerRenderModes, "experimental.register render modes", "register render modes at start" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( experimental.skipRenderOnRebuild, "experimental.skip render on rebuild", "skip frames that rebuild" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.stageBuffers, "invariant.default stage buffers", "stage buffer writes" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.deferBufferDestroy, "invariant.default defer buffer destroy", "defer buffer destroy until unused" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.commandBufferImmediate, "invariant.default command buffer immediate", "wait on one-off command buffers" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.nBufferedUniform, "invariant.n-buffered uniform", "a uniform buffer per frame in flight" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.multithreadedRecording, "invariant.multithreaded recording", "record render modes on threads" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.waitOnRenderEnd, "invariant.wait on render end", "CPU waits for each frame" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.individualPipelines, "invariant.individual pipelines", "pipelines per graphic" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( invariant.deferredMode, "invariant.deferred mode", "deferred pass mode; none = default" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.deferred, "pipelines.deferred", "deferred shading" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.vsync, "pipelines.vsync", "vsync" ).among( json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( pipelines.hdr, "pipelines.hdr", "HDR with tonemapping" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.culling, "pipelines.culling", "cull multi-draw graphics per view" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.occlusion, "pipelines.occlusion", "occlusion culling (needs culling)" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.bloom, "pipelines.bloom", "bloom" ).among( json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( pipelines.dof, "pipelines.dof", "depth of field" ).among( json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( pipelines.rt, "pipelines.rt", "ray traced shadows and GI (RT devices)" ).among( json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( pipelines.fsr, "pipelines.fsr", "FSR upscaling" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( pipelines.postProcess, "pipelines.postProcess", "post process (shader name or true)" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( formats.color, "formats.color", "colour attachment format; none = default" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( formats.depth, "formats.depth", "depth attachment format; none = default" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( versions, "versions", "per version: extensions, features, feature chain" ).effects( RENDERER_AGAIN ),
		LIMEN_PROPERTY( post, "post", "post passes in order; a scene's override by name" ).effects( limen::settings::VIEW_AGAIN ),
	} );
	return table;
}

namespace {
	static limen::init::Registration configurationBlock( []{ limen::settings::add( "engine.ext.vulkan", ext::vulkan::configuration, "vulkan" ); } );

	// the renderer's settings from engine.ext.vulkan (ext::vulkan::configuration), as it starts
	void configure( ext::json::Value& ) {
		const auto& config = ext::vulkan::configuration;
		namespace settings = ext::vulkan::settings;

		// how long a wait for the GPU may take before it is taken for a hang (the device lost): seconds, 0: forever
		settings::defaultTimeout = config.timeout > 0 ? (size_t) ( config.timeout * 1.0e9 ) : UINT64_MAX;
		settings::validation::enabled = config.validation.enabled;
		settings::validation::messages = config.validation.messages;
		settings::validation::checkpoints = config.validation.checkpoints;
		settings::validation::filters = config.validation.filters;
		settings::experimental::batchQueueSubmissions = config.experimental.batchQueueSubmissions;
		settings::experimental::memoryBudgetBit = config.experimental.memoryBudget;
		settings::experimental::registerRenderMode = config.experimental.registerRenderModes;
		settings::experimental::rebuildOnTickBegin = config.experimental.rebuildOnTickBegin;
		settings::experimental::skipRenderOnRebuild = config.experimental.skipRenderOnRebuild;
		settings::defaultStageBuffers = config.invariant.stageBuffers;
		settings::defaultDeferBufferDestroy = config.invariant.deferBufferDestroy;
		settings::defaultCommandBufferImmediate = config.invariant.commandBufferImmediate;
		settings::nBufferedUbos = config.invariant.nBufferedUniform;
		settings::invariant::multithreadedRecording = config.invariant.multithreadedRecording;
		settings::invariant::waitOnRenderEnd = config.invariant.waitOnRenderEnd;
		settings::invariant::individualPipelines = config.invariant.individualPipelines;
		settings::invariant::deferredMode = config.invariant.deferredMode;
		limen::renderer::settings::msaa = config.framebuffer.msaa;

		if ( ext::json::isArray( config.framebuffer.size ) && config.framebuffer.size.size() > 2 && config.framebuffer.size[2].is<limen::stl::string>() ) {
			const limen::stl::string filter = limen::string::lowercase( config.framebuffer.size[2].as<limen::stl::string>() );
			if ( filter == "nearest" ) settings::swapchainUpscaleFilter = ext::vulkan::enums::Filter::NEAREST;
			else if ( filter == "linear" ) settings::swapchainUpscaleFilter = ext::vulkan::enums::Filter::LINEAR;
		}

		settings::version = config.version;
		settings::gpuID = config.gpu.is<size_t>() ? config.gpu.as<size_t>() : (size_t) -1; // ("auto", or none)

		// what each version up to its own asks for (rebuilt: a restart's is the same as the first's)
		settings::requested::deviceExtensions.clear();
		settings::requested::instanceExtensions.clear();
		settings::requested::deviceFeatures.clear();
		settings::requested::featureChain = ext::json::object();
		const auto strings = []( const ext::json::Value& level, const char* key, const char* inner, limen::stl::vector<limen::stl::string>& into ) {
			if ( !ext::json::isObject( level ) || !level.contains( key ) ) return;
			const ext::json::Value* list = &level[key];
			if ( inner ) { if ( !ext::json::isObject( *list ) || !list->contains( inner ) ) return; list = &(*list)[inner]; }
			for ( const auto& name : *list ) if ( name.is<limen::stl::string>() ) into.emplace_back( name.as<limen::stl::string>() );
		};
		for ( const char* version : { "1.0", "1.1", "1.2", "1.3" } ) {
			if ( std::atof( version ) > settings::version || !ext::json::isObject( config.versions ) || !config.versions.contains( version ) ) continue;
			const auto& level = config.versions[version];
			strings( level, "extensions", "device", settings::requested::deviceExtensions );
			strings( level, "extensions", "instance", settings::requested::instanceExtensions );
			strings( level, "features", NULL, settings::requested::deviceFeatures );
			limen::stl::vector<limen::stl::string> chain;
			strings( level, "featureChain", NULL, chain );
			for ( const auto& key : chain ) settings::requested::featureChain[key] = true;
		}

		settings::invariant::deviceAddressing = settings::requested::featureChain["physicalDeviceVulkan12"].as<bool>(false) || settings::requested::featureChain["bufferDeviceAddress"].as<bool>(false);

		settings::pipelines::vsync = config.pipelines.vsync;
		settings::pipelines::culling = config.pipelines.culling;
		settings::pipelines::occlusion = config.pipelines.culling && config.pipelines.occlusion;
		settings::pipelines::deferred = config.pipelines.deferred;
		settings::pipelines::hdr = config.pipelines.hdr;
		settings::pipelines::bloom = config.pipelines.bloom;
		settings::pipelines::dof = config.pipelines.dof;
		settings::pipelines::rt = config.pipelines.rt;
		settings::pipelines::postProcess = config.pipelines.postProcess.is<limen::stl::string>() || config.pipelines.postProcess.as<bool>( false );
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		settings::pipelines::fsr = config.pipelines.fsr;
	#endif

		for ( const auto& [format, into] : { std::pair<const limen::stl::string*, ext::vulkan::enums::Format::type_t*>{ &config.formats.color, &settings::formats::color }, { &config.formats.depth, &settings::formats::depth } } ) {
			if ( format->empty() ) continue;
			*into = ext::vulkan::formatFromString( limen::string::replace( limen::string::uppercase( *format ), " ", "_" ) );
		}

	#if LIMEN_USE_OPENVR
		// VR: its resolution is the window's before the renderer starts; its runtime is started once a process (it stops with the engine), its render mode is created with the renderer (initialize)
		static bool vrStarted = false;
		if ( !vrStarted ) {
			vrStarted = true;
			auto& configVrJson = limen::config["engine"]["ext"]["vr"];
			ext::openvr::enabled = configVrJson["enable"].as( ext::openvr::enabled );
			if ( ext::openvr::enabled && (ext::openvr::enabled = ext::openvr::initialize())) {
				ext::openvr::recommendedResolution( limen::renderer::settings::width, limen::renderer::settings::height );
				LIMEN_MSG_DEBUG_IN(Render, "VR Resolution: {}, {}", limen::renderer::settings::width, limen::renderer::settings::height);
			}
		}
	#endif
	}

	pod::Image captureFrame( limen::renderer::Capture capture ) {
		if ( !ext::vulkan::states::initialized ) return {};
		if ( capture == limen::renderer::Capture::SWAPCHAIN ) return ext::vulkan::getRenderMode( "Swapchain", true ).screenshot( ext::vulkan::states::currentBuffer ? 0 : 1 );
		if ( capture == limen::renderer::Capture::FEED ) {
			for ( auto* mode : ext::vulkan::getRenderModes( "Deferred", false ) ) if ( mode->metadata.offscreen && mode->hasAttachment( "color" ) ) return mode->screenshot( mode->getAttachmentIndex( "color" ) );
			return {};
		}
		// the scene render mode composites out of `output`; with no scene up, the Gui's `color` is what is on screen
		auto* renderMode = ext::vulkan::hasRenderMode( "", true ) ? &ext::vulkan::getRenderMode( "", true ) : &ext::vulkan::getRenderMode( "Deferred", false ); // the window's view's (unnamed; a feed's is named)
		size_t attachment = capture == limen::renderer::Capture::GUI ? SIZE_MAX : renderMode->getAttachmentIndex( "output" );
		if ( attachment == SIZE_MAX ) {
			renderMode = &ext::vulkan::getRenderMode( "Gui", true );
			attachment = renderMode->getAttachmentIndex( "color" );
		}
		if ( attachment == SIZE_MAX ) return {};
		return renderMode->screenshot( attachment );
	}


	const limen::renderer::Backend backend = {
		.name = "vulkan",
		.configure = configure,
		.initialize = []{ ext::vulkan::initialize(); ext::vulkan::initializeOverlay(); },
		.tick = []{ ext::vulkan::tickDrawables(); ext::vulkan::tickImmediates(); ext::vulkan::tickRayTracing(); ext::vulkan::tickBakes(); ext::vulkan::tick(); ext::vulkan::tickViews(); }, // (drawables rebound to arrays the engine's tick grew, the TLAS of the objects it sent, and the bakes' frames, before anything is recorded)
		.render = ext::vulkan::render,
		.synchronize = ext::vulkan::synchronize,
		.flush = ext::vulkan::flushCommandBuffers,
		.destroy = []{ ext::vulkan::destroyOverlay(); ext::vulkan::tickBakes( true ); ext::vulkan::tickViews( true ); ext::vulkan::destroy(); },
		.screenshot = captureFrame,
		.describe = ext::vulkan::describe,
		.lost = []{ return ext::vulkan::states::lost.load(); },
		.traces = []{ return ext::vulkan::settings::pipelines::rt; },
		.lose = []{ ext::vulkan::deviceLost( VK_ERROR_DEVICE_LOST ); },
		.caps = {
			.overlayShapes = true,
			.cubes = true,
			.shadows = true,
			.lights = 1024,
			.rt = true,
			.gi = true,
			.post = true,
		#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
			.upscale = true,
		#endif
		#if LIMEN_USE_OPENVR
			.vr = true,
		#endif
			.bake = true,
			.motion = true,
			.regions = true,
		},
		.createTexture = ext::vulkan::createTexture,
		.updateTexture = ext::vulkan::updateTexture,
		.updateTextureRegion = ext::vulkan::updateTextureRegion,
		.destroyTexture = ext::vulkan::destroyTexture,
		.overlay = ext::vulkan::overlay,
		.worldText = ext::vulkan::worldText,
		.debug = ext::vulkan::debug,
		.worldSprites = ext::vulkan::worldSprites,
		.particles = ext::vulkan::particles,
		.createView = ext::vulkan::createView,
		.destroyView = ext::vulkan::destroyView,
		.setScale = ext::vulkan::setScale,
		.setCamera = ext::vulkan::setCamera,
		.setSettings = ext::vulkan::setSettings,
		.setSky = ext::vulkan::setSky,
		.setShadows = ext::vulkan::setShadows,
		.setScene = ext::vulkan::setScene,
		.setPost = ext::vulkan::setPost,
		.setGI = ext::vulkan::setGI,
		.setPortals = ext::vulkan::setPortals,
		.viewTexture = ext::vulkan::viewTexture,
		.createScene = ext::vulkan::createScene,
		.destroyScene = ext::vulkan::destroyScene,
		.uploadArray = ext::vulkan::uploadArray,
		.downloadArray = ext::vulkan::downloadArray,
		.arrayBytes = ext::vulkan::arrayBytes,
		.arrayLimit = ext::vulkan::arrayLimit,
		.setImages = ext::vulkan::setImages,
		.registerMesh = ext::vulkan::registerMesh,
		.updateMesh = ext::vulkan::updateMesh,
		.destroyMesh = ext::vulkan::destroyMesh,
		.addDrawable = ext::vulkan::addDrawable,
		.removeDrawable = ext::vulkan::removeDrawable,
		.updateDraws = ext::vulkan::updateDraws,
		.addressesOf = ext::vulkan::addressesOf,
		.bake = ext::vulkan::bake,
		.baked = ext::vulkan::baked,
		.bakedLayer = ext::vulkan::bakedLayer,
		.destroyBake = ext::vulkan::destroyBake,
	};
	[[maybe_unused]] const bool registered = limen::renderer::registerBackend( backend );
}

// for the console: its passes, and whether it draws to a window
limen::stl::string ext::vulkan::describe() {
	limen::stl::string names;
	for ( auto* renderMode : ext::vulkan::renderModes ) names += ( names.empty() ? "" : "," ) + renderMode->getName();
	return FMT_FORMAT( "renderModes={} surfaceless={}", names.empty() ? "none" : names, ext::vulkan::device.surfaceless );
}
#endif
