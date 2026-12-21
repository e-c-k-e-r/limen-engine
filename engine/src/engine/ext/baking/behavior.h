#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace BakingBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector2ui size = {};

			uf::stl::string file = ""; // lightmap path under root, %i: the layer
			uf::stl::string root = "";
			uf::stl::string output = "./lightmap.png"; // file under root
			uf::renderer::BakeDesc desc; // samples, bounces, frame, rays; size and layers are set from this behaviour
			size_t dilate = 2; // texels
			uf::renderer::BakeId bake = 0; // from uf::renderer::bake
			bool accumulated = false;

			struct {
				size_t shadows = 1024;
				size_t layers = 1;
			} max;
			struct {
				size_t lights = 0;
				size_t shadows = 0;
				size_t update = 0;
			} previous;
			struct {
				uf::stl::string mode = "rendered";
				uf::stl::string value = "";
				bool quits = true;
			} trigger;
			struct {
				bool map = false;
			} initialized;
			// starts once the scene's static lights settle, at least one and none added or removed for `settle` seconds, and their shadow maps are drawn; `wait` seconds at most
			struct {
				double at = 0; // 2 s after creation at the soonest
				double changed = 0;
				size_t lights = SIZE_MAX;
				float settle = 1.0f;
				float wait = 30.0f;
				bool asked = false;
			} start;
			bool cull = false;
			// on a root: `graph.baking.enabled` as set, and active: draws baked into it, unless its model is not bakeable
			bool enabled = true;
			bool active = false;

			void loaded(); // derived state, once its description is read
			enum Changes : uint32_t { BAKE = 1 }; // a root's `enabled`: redraws
			static const uf::property::Table& properties();
			// a root's `graph.baking.*` and `enabled`; size, folder and layers from its model; `graph.baking.resolution` is the importer's
			static const uf::property::Table& ofGraph();
		);
	}
}