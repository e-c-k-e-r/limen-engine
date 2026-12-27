#pragma once

#include <limen/config.h>
#include <limen/engine/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/graphic/graphic.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/property/property.h>
#include <limen/engine/graph/exporter.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/memory/map.h>

namespace limen {
	namespace ExtSceneBehavior {
		// property change effects: view scale, sky box; view settings such as noise, post passes and PVR modes apply when the view is recreated
		enum Changes : uint32_t { SCALE = 1, SKY = 2, VIEW = 4 };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				bool enabled = true;
				uint32_t max = 256;
				pod::Vector4f ambient = {0,0,0,1};
				pod::Vector4f specular = {1,1,1,1};
				float exposure = 1.0f;
				float gamma = 1.0f;
				bool useLightmaps = true;
				uint8_t curve = 0; // limen::renderer::ViewSettings::Curve
				struct { bool enabled = false; float min = 0.5f, max = 2.0f, rate = 1.0f, bright = 0.02f, target = 0.6f, floor = 0.03f, hold = -1.0f; } adaptation; // (the view's)
			} light;
			limen::stl::vector<pod::Light> lights; // this frame's LIGHTS array, rebuilt each tick
			struct {
				float threshold = 1.0f;
				float smoothness = 1.0f;
				uint32_t size = 1;
				float scale = 1.0f; // how strong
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
					limen::stl::string filename = "/skybox/%d.png";
				} box;
			} sky;

			struct {
				float scale = 1.0f;
			} framebuffer;
			limen::renderer::RtSettings rt; // path tracer, over the settings' engine.scenes.rt
			decltype( limen::renderer::ViewDesc::noise ) noise; // view creation settings
			limen::stl::vector<limen::renderer::Post> post;
			limen::stl::map<limen::stl::string, limen::stl::string> menus; // Gui file per menu name, default /gui/<name>/main.json
			limen::stl::map<limen::stl::string, float> volumes; // audio volumes by name: bgm, sfx, voice; a user-set one wins
			decltype( limen::renderer::ViewDesc::pvr ) pvr;
			limen::stl::vector<pod::Vector4f> clearValues; // per render target attachment, in order; none: black
			// the editor's Export tab: `exporter`, a limen::graph::Exporter applied over each model's; packed into one file by default
			limen::graph::Exporter exporter = []{ limen::graph::Exporter e; e.pack = true; return e; }();
			// the editor's Bake tab: paths per texel, bounces, max lights and shadows (the size is the model's pages')
			struct { uint32_t samples = 64; uint32_t bounces = 3; uint32_t lights = 16; } bake;

			static const limen::property::Table& properties();
		);

	}
}