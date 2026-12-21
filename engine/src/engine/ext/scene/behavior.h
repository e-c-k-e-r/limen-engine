#pragma once

#include <uf/config.h>
#include <uf/engine/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/property/property.h>
#include <uf/engine/graph/exporter.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/memory/map.h>

namespace ext {
	namespace ExtSceneBehavior {
		// property change effects: view scale, sky box; view settings such as noise, post passes and PVR modes apply when the view is recreated
		enum Changes : uint32_t { SCALE = 1, SKY = 2, VIEW = 4 };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				bool enabled = true;
				uint32_t max = 256;
				pod::Vector4f ambient = {0,0,0,1};
				pod::Vector4f specular = {1,1,1,1};
				float exposure = 1.0f;
				float gamma = 1.0f;
				bool useLightmaps = true;
			} light;
			uf::stl::vector<pod::Light> lights; // this frame's LIGHTS array, rebuilt each tick
			struct {
				float threshold = 1.0f;
				float smoothness = 1.0f;
				uint32_t size = 1;
				bool outOfDate = true;
			} bloom;
			struct {
				float distance = 7.5f; // 5 to 10
				float range = 40.0f; // 30 to 50
				float maxCoc = 0.6f; // 0.5 to 0.7
				float nearPlane = 0.0f;
				bool autofocus = true;
				float speed = 4.0f;
				float skyScale = 0.0f;
				size_t skyFrame = 0;
				uint64_t last = 0;
				bool outOfDate = true;
			} dof;
			struct {
				bool enabled = true;
				int samples = 4;
				int max = 8;
				uint32_t update = 4;
				uint32_t refresh = 600;
				bool cache = true;
				uint32_t typeMap = 1;
				// during a bake a static sun's map covers the world's bounds, since the bake is lit everywhere, not just near the eye's cascades
				struct { bool covers = false; pod::Vector3f min = {}, max = {}; } world;
			} shadow;
			struct {
				uint32_t mode = 0;
				uint32_t scalar = 0;
				pod::Vector4f parameters = {0,0,0,0};
				int8_t time = 3; // parameter index holding the time, -1: none
				
				bool invalidated = true;

				uint32_t frameAccumulate = 0;
				uint32_t frameAccumulateLimit = 0;
				bool frameAccumulateReset = false;
				bool init3D = true;
			} shader;
			struct {
				pod::Vector3f color = {1,1,1};
				float stepScale = 16.0f;
				float absorbtion = 0.85f;
				pod::Vector2f range = {};
				struct {
					pod::Vector4f offset = {};
					float timescale = 0.5f; 
					float threshold = 0.5f; 
					float multiplier = 5.0f;
					float scale = 50.0f;
				} density;
				// `light.fog.distance`: from, to, most, and color; else the graph's
				pod::Vector3f distance = {};
				pod::Vector3f distanceColor = { 1, 1, 1 };
			} fog;
			struct {
				struct {
					uf::stl::string filename = "/skybox/%d.png";
				} box;
			} sky;

			struct {
				float scale = 1.0f;
			} framebuffer;
			uf::renderer::RtSettings rt; // path tracer, over the settings' engine.scenes.rt
			decltype( uf::renderer::ViewDesc::noise ) noise; // view creation settings
			uf::stl::vector<uf::renderer::Post> post;
			uf::stl::map<uf::stl::string, uf::stl::string> menus; // Gui file per menu name, default /gui/<name>/main.json
			uf::stl::map<uf::stl::string, float> volumes; // audio volumes by name: bgm, sfx, voice; a user-set one wins
			decltype( uf::renderer::ViewDesc::pvr ) pvr;
			uf::stl::vector<pod::Vector4f> clearValues; // per render target attachment, in order; none: black
			// the editor's Export tab: `exporter`, a uf::graph::Exporter applied over each model's; packed into one file by default
			uf::graph::Exporter exporter = []{ uf::graph::Exporter e; e.pack = true; return e; }();
			// the editor's Bake tab: lightmap size, paths per texel, bounces, max lights and shadows
			struct { uint32_t resolution = 512; uint32_t samples = 64; uint32_t bounces = 3; uint32_t lights = 16; } bake;

			static const uf::property::Table& properties();
		);

	}
}