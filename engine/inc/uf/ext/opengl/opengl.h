#pragma once

#include <uf/ext/opengl/ogl.h>
#include <uf/utils/renderer/backend.h>
#include <uf/ext/opengl/enums.h>
#include <uf/ext/opengl/device.h>
#include <uf/ext/opengl/swapchain.h>
#include <uf/ext/opengl/rendermodes/base.h>

#include <uf/engine/scene/scene.h>

namespace uf { namespace renderer { typedef uint32_t SceneId; enum class SceneArray : uint8_t; } } // (uf/utils/renderer/backend.h's)
namespace ext {
	namespace opengl {
		namespace settings {
			using uf::renderer::settings::width;
			using uf::renderer::settings::height;
			using uf::renderer::settings::msaa;
			extern UF_API bool defaultStageBuffers;
			extern UF_API bool defaultDeferBufferDestroy;
			extern UF_API bool defaultCommandBufferWait;
			extern UF_API size_t viewCount;
			extern UF_API size_t scratchBufferAlignment;
			extern UF_API size_t scratchBufferInitialSize;
			extern UF_API size_t defaultTimeout;

			constexpr size_t maxViews = 6;

			extern UF_API uf::stl::vector<uf::stl::string> requestedDeviceFeatures;
			extern UF_API uf::stl::vector<uf::stl::string> requestedDeviceExtensions;
			extern UF_API uf::stl::vector<uf::stl::string> requestedInstanceExtensions;
			
			extern UF_API ext::opengl::enums::Filter::type_t swapchainUpscaleFilter;

			namespace experimental {
				using uf::renderer::settings::experimental::dedicatedThread;
				extern UF_API bool rebuildOnTickBegin;
				extern UF_API bool batchQueueSubmissions;
				extern UF_API bool registerRenderMode;
				extern UF_API bool skipRenderOnRebuild;
			}

			namespace validation {
				extern UF_API bool enabled;
				extern UF_API bool messages;
				extern UF_API bool checkpoints;
				extern UF_API uf::stl::vector<uf::stl::string> filters;
			}

			namespace invariant {
				extern UF_API bool waitOnRenderEnd;
				extern UF_API bool individualPipelines;
				extern UF_API bool multithreadedRecording;

				extern UF_API uf::stl::string deferredMode;
				extern UF_API bool multiview;
			}

			namespace pipelines {
				extern UF_API bool vsync;
				extern UF_API bool culling;

				namespace names {
					extern UF_API uf::stl::string vsync;
					extern UF_API uf::stl::string culling;
				}
			}
			
			namespace formats {
				extern UF_API GLhandle(VkColorSpaceKHR) colorSpace;
				extern UF_API ext::opengl::enums::Format::type_t color;
				extern UF_API ext::opengl::enums::Format::type_t depth;
			}
		}
		namespace states {
			using uf::renderer::states::rebuild;
			using uf::renderer::states::resized;
			extern UF_API uint32_t currentBuffer;

			extern UF_API uint32_t frameAccumulate;
			extern UF_API bool frameAccumulateReset;
		}

		extern UF_API Device device;
		extern UF_API std::mutex mutex;
		extern UF_API std::mutex immediateModeMutex;

	//	extern UF_API RenderMode* currentRenderMode;
		extern UF_API uf::stl::vector<RenderMode*> renderModes;
		extern UF_API uf::ThreadUnique<RenderMode*> currentRenderMode;
		extern UF_API uf::stl::unordered_map<uf::stl::string, ext::opengl::RenderMode*> renderModesMap;
		
		bool UF_API hasRenderMode( const uf::stl::string&, bool = true );
		RenderMode& UF_API addRenderMode( RenderMode*, const uf::stl::string& = "" );
		RenderMode& UF_API getRenderMode( const uf::stl::string&, bool = true );
		uf::stl::vector<RenderMode*> UF_API getRenderModes( const uf::stl::string&, bool = true );
		uf::stl::vector<RenderMode*> UF_API getRenderModes( const uf::stl::vector<uf::stl::string>&, bool = true );
		void UF_API removeRenderMode( RenderMode*, bool = true );
		// out of what is drawn and found by name, not destroyed: one freed later (an unloaded scene's: the GC frees it a frame on, after the next scene's is created)
		void UF_API unregisterRenderMode( RenderMode* );
		// a renderer scene's array (uf::renderer::uploadArray), which the engine's graph graphics alias until they are the backend's
		Buffer& UF_API sceneArray( uf::renderer::SceneId, uf::renderer::SceneArray );
		RenderMode* UF_API getCurrentRenderMode();
		RenderMode* UF_API getCurrentRenderMode( uf::thread::id_t );
		void UF_API setCurrentRenderMode( RenderMode* renderMode );
		void UF_API setCurrentRenderMode( RenderMode* renderMode,  uf::thread::id_t );

		void UF_API initialize( /*uint8_t = 0*/ );
		void UF_API tick();
		void UF_API render();
		void UF_API destroy();
		void UF_API synchronize( uint8_t = 0b11 );
		uf::stl::string UF_API allocatorStats();
		// a frame, drawn and swapped in now (the scene and the GUI share the one framebuffer); empty on GLdc
		pod::Image UF_API screenshot();

		ext::opengl::enums::Format::type_t UF_API formatFromString( const uf::stl::string& );

		uf::stl::string UF_API errorString();
		uf::stl::string UF_API errorString( GLenum );
	};
}