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
		// what a change of a property makes again (uf::property): the view's scale, its sky box; the view's own (its noise, post passes, the PVR's modes) are taken when it is made again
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
			uf::stl::vector<pod::Light> lights; // its LIGHTS array as this frame gave it (gathered and filled each tick)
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
				// while a bake goes on: a sun that stays has its map of the world's bounds (what it bakes is lit over all of it, where its cascades are about the eye)
				struct { bool covers = false; pod::Vector3f min = {}, max = {}; } world;
			} shadow;
			struct {
				uint32_t mode = 0;
				uint32_t scalar = 0;
				pod::Vector4f parameters = {0,0,0,0};
				int8_t time = 3; // which of its parameters is the time (-1: none)
				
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
				// by distance (`light.fog.distance`: from, to, most, color), else its graph's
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
			uf::renderer::RtSettings rt; // the path tracer's (over the settings' engine.scenes.rt)
			decltype( uf::renderer::ViewDesc::noise ) noise; // what its view is made with
			uf::stl::vector<uf::renderer::Post> post;
			uf::stl::map<uf::stl::string, uf::stl::string> menus; // the Gui a menu of a name opens (one not said: /gui/<name>/main.json)
			uf::stl::map<uf::stl::string, float> volumes; // the audio's volumes it sets, by name (bgm, sfx, voice: one the user set stays theirs)
			decltype( uf::renderer::ViewDesc::pvr ) pvr;
			uf::stl::vector<pod::Vector4f> clearValues; // a render target's attachments', in order (none: black)
			// how its models are exported (the editor's Export tab): its `exporter`, its own table (uf::graph::Exporter), put over each model's; as one file unless it says not
			uf::graph::Exporter exporter = []{ uf::graph::Exporter e; e.pack = true; return e; }();
			// what a model of it is baked with (the editor's Bake tab): its lightmaps' size, paths a texel, bounces, the lights (and their shadows) at most
			struct { uint32_t resolution = 512; uint32_t samples = 64; uint32_t bounces = 3; uint32_t lights = 16; } bake;

			static const uf::property::Table& properties();
		);

	}
}