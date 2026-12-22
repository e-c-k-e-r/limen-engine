#pragma once

#include <limen/config.h>
#include <limen/engine/property/property.h>
#include <limen/utils/renderer/backend.h>

#include <cmath>

namespace limen {
	namespace scene {
		// engine.scenes as limen::settings blocks: the renderer tables, path tracer and GI, read as they are set
		// a scene uses these lights and path tracer unless it sets its own, limen::ExtSceneBehavior; engine.scenes.lights is the scene's own table
		struct LIMEN_API Settings {
			bool sky = true; // its sky box is drawn
			struct { uint32_t textures2D = 4096, texturesCube = 256, textures3D = 128; } max; // the most images of each kind in the shaders' arrays (textures.max: the device may hold fewer)
			struct Rt : limen::renderer::RtSettings {
				uint32_t filter = 0; // the a-trous filter's passes over its light (3 at most)
				bool emitters = true; // what glows is sampled as a light
			} rt;
			struct Gi {
				bool enabled = false; // `static`: the static world's field and its radiance
				bool cascades = false;
				uint32_t screen = 2;
				float reach = 0.0f;
				float voxel = 0.25f;
				uint32_t band = 3;
				float spacing = 1.0f;
				float feedback = 0.0f;
				float distance = 12.0f;
				uint32_t spread = 4;
				float lightmapped = 0.0f;
				bool lightmasks = true;
				bool freeze = true;
				uint32_t idle = 120;
				bool dynamic = true;
				// test bench: materials whose name has `match` get this roughness and metallic, nan leaves it
				struct Glossy { limen::stl::string match; float roughness = NAN, metallic = NAN; static const limen::property::Table& properties(); };
				struct { bool proxies = false; uint32_t compileDelay = 0; limen::stl::vector<Glossy> glossy; } debug;
			} gi;

			static const limen::property::Table& properties(); // engine.scenes: sky, textures.max
			static const limen::property::Table& rtProperties(); // engine.scenes.rt
			static const limen::property::Table& giProperties(); // engine.scenes.gi
		};
		extern LIMEN_API Settings settings;
	}
}
