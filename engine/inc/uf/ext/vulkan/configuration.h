#pragma once

#include <uf/config.h>
#include <uf/engine/property/property.h>
#include <uf/utils/renderer/backend.h>

namespace ext {
	namespace vulkan {
		// engine.ext.vulkan as it is said (a block of uf::settings): what the renderer's settings are made from as it starts (configure), and its post passes
		struct UF_API Configuration {
			float version = 1.3f;
			ext::json::Value gpu; // its device's ID ("auto" or none: the one that has the most of what is asked)
			float timeout = 0.0f;
			struct { bool enabled = false, messages = false, checkpoints = false; uf::stl::vector<uf::stl::string> filters; } validation;
			struct { uint32_t msaa = 1; ext::json::Value size; } framebuffer;
			struct { bool rebuildOnTickBegin = false, batchQueueSubmissions = true, memoryBudget = true, registerRenderModes = true, skipRenderOnRebuild = false; } experimental;
			struct { bool stageBuffers = true, deferBufferDestroy = true, commandBufferImmediate = false, nBufferedUniform = true, multithreadedRecording = true, waitOnRenderEnd = false, individualPipelines = true; uf::stl::string deferredMode; } invariant;
			struct { bool deferred = true, vsync = true, hdr = true, culling = false, occlusion = false, bloom = false, dof = false, rt = false, fsr = false; ext::json::Value postProcess; } pipelines;
			struct { uf::stl::string color, depth; } formats;
			ext::json::Value versions; // by version: the instance's and device's extensions, the features and the feature chain asked for
			uf::stl::vector<uf::renderer::Post> post; // a scene's `post` overrides by name

			static const uf::property::Table& properties();
		};
		extern UF_API Configuration configuration;
	}
}
