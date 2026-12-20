#pragma once

#include <uf/config.h>
#include <uf/engine/property/property.h>
#include <uf/utils/renderer/backend.h>

#include <cmath>

namespace uf {
	namespace scene {
		// the scenes' settings (engine.scenes, uf::settings' blocks): what the renderer's tables hold, the path tracer's and the GI's, read as they are set
		// (a scene's lights and path tracer are these unless it says its own: ext::ExtSceneBehavior; engine.scenes.lights is the scene's own table's)
		struct UF_API Settings {
			bool sky = true; // its sky box is drawn
			struct { uint32_t textures2D = 4096, texturesCube = 256, textures3D = 128; } max; // the most images of each kind in the shaders' arrays (textures.max: the device may hold fewer)
			struct Rt : uf::renderer::RtSettings {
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
				// test bench: materials whose name has `match` get this roughness and metallic (NaN: kept)
				struct Glossy { uf::stl::string match; float roughness = NAN, metallic = NAN; static const uf::property::Table& properties(); };
				struct { bool proxies = false; uint32_t compileDelay = 0; uf::stl::vector<Glossy> glossy; } debug;
			} gi;

			static const uf::property::Table& properties(); // engine.scenes: sky, textures.max
			static const uf::property::Table& rtProperties(); // engine.scenes.rt
			static const uf::property::Table& giProperties(); // engine.scenes.gi
		};
		extern UF_API Settings settings;
	}
}
