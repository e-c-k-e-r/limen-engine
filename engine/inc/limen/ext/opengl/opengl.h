#pragma once

#include <limen/ext/opengl/ogl.h>
#include <limen/utils/renderer/backend.h>
#include <limen/ext/opengl/enums.h>
#include <limen/ext/opengl/device.h>
#include <limen/ext/opengl/swapchain.h>
#include <limen/ext/opengl/rendermodes/base.h>

#include <limen/engine/scene/scene.h>

namespace limen { namespace renderer { typedef uint32_t SceneId; enum class SceneArray : uint8_t; } } // (limen/utils/renderer/backend.h's)
namespace ext {
	namespace opengl {
		namespace settings {
			using limen::renderer::settings::width;
			using limen::renderer::settings::height;
			using limen::renderer::settings::msaa;
			extern LIMEN_API bool defaultStageBuffers;
			extern LIMEN_API bool defaultDeferBufferDestroy;
			extern LIMEN_API bool defaultCommandBufferWait;
			extern LIMEN_API size_t viewCount;
			extern LIMEN_API size_t scratchBufferAlignment;
			extern LIMEN_API size_t scratchBufferInitialSize;
			extern LIMEN_API size_t defaultTimeout;

			constexpr size_t maxViews = 6;

			extern LIMEN_API limen::stl::vector<limen::stl::string> requestedDeviceFeatures;
			extern LIMEN_API limen::stl::vector<limen::stl::string> requestedDeviceExtensions;
			extern LIMEN_API limen::stl::vector<limen::stl::string> requestedInstanceExtensions;
			
			extern LIMEN_API ext::opengl::enums::Filter::type_t swapchainUpscaleFilter;

			namespace experimental {
				using limen::renderer::settings::experimental::dedicatedThread;
				extern LIMEN_API bool rebuildOnTickBegin;
				extern LIMEN_API bool batchQueueSubmissions;
				extern LIMEN_API bool registerRenderMode;
				extern LIMEN_API bool skipRenderOnRebuild;
			}

			namespace validation {
				extern LIMEN_API bool enabled;
				extern LIMEN_API bool messages;
				extern LIMEN_API bool checkpoints;
				extern LIMEN_API limen::stl::vector<limen::stl::string> filters;
			}

			namespace invariant {
				extern LIMEN_API bool waitOnRenderEnd;
				extern LIMEN_API bool individualPipelines;
				extern LIMEN_API bool multithreadedRecording;

				extern LIMEN_API limen::stl::string deferredMode;
				extern LIMEN_API bool multiview;
			}

			namespace pipelines {
				extern LIMEN_API bool vsync;
				extern LIMEN_API bool culling;

				namespace names {
					extern LIMEN_API limen::stl::string vsync;
					extern LIMEN_API limen::stl::string culling;
				}
			}
			
			namespace formats {
				extern LIMEN_API GLhandle(VkColorSpaceKHR) colorSpace;
				extern LIMEN_API ext::opengl::enums::Format::type_t color;
				extern LIMEN_API ext::opengl::enums::Format::type_t depth;
			}
		}
		namespace states {
			using limen::renderer::states::rebuild;
			using limen::renderer::states::resized;
			using limen::renderer::states::rerecord;
			extern LIMEN_API uint32_t currentBuffer;

			extern LIMEN_API uint32_t frameAccumulate;
			extern LIMEN_API bool frameAccumulateReset;
		}

		extern LIMEN_API Device device;
		extern LIMEN_API std::mutex mutex;
		extern LIMEN_API std::mutex immediateModeMutex;

	//	extern LIMEN_API RenderMode* currentRenderMode;
		extern LIMEN_API limen::stl::vector<RenderMode*> renderModes;
		extern LIMEN_API limen::ThreadUnique<RenderMode*> currentRenderMode;
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, ext::opengl::RenderMode*> renderModesMap;
		
		bool LIMEN_API hasRenderMode( const limen::stl::string&, bool = true );
		RenderMode& LIMEN_API addRenderMode( RenderMode*, const limen::stl::string& = "" );
		RenderMode& LIMEN_API getRenderMode( const limen::stl::string&, bool = true );
		limen::stl::vector<RenderMode*> LIMEN_API getRenderModes( const limen::stl::string&, bool = true );
		limen::stl::vector<RenderMode*> LIMEN_API getRenderModes( const limen::stl::vector<limen::stl::string>&, bool = true );
		void LIMEN_API removeRenderMode( RenderMode*, bool = true );
		// out of what is drawn and found by name, not destroyed: one freed later (an unloaded scene's: the GC frees it a frame on, after the next scene's is created)
		void LIMEN_API unregisterRenderMode( RenderMode* );
		// a renderer scene's array (limen::renderer::uploadArray), which the engine's graph graphics alias until they are the backend's
		Buffer& LIMEN_API sceneArray( limen::renderer::SceneId, limen::renderer::SceneArray );
		RenderMode* LIMEN_API getCurrentRenderMode();
		RenderMode* LIMEN_API getCurrentRenderMode( limen::thread::id_t );
		void LIMEN_API setCurrentRenderMode( RenderMode* renderMode );
		void LIMEN_API setCurrentRenderMode( RenderMode* renderMode,  limen::thread::id_t );

		void LIMEN_API initialize( /*uint8_t = 0*/ );
		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API destroy();
		void LIMEN_API synchronize( uint8_t = 0b11 );
		limen::stl::string LIMEN_API allocatorStats();
		// a frame, drawn and swapped in now (the scene and the GUI share the one framebuffer); empty on GLdc
		pod::Image LIMEN_API screenshot();

		ext::opengl::enums::Format::type_t LIMEN_API formatFromString( const limen::stl::string& );

		limen::stl::string LIMEN_API errorString();
		limen::stl::string LIMEN_API errorString( GLenum );
	};
}