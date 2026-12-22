#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace BakingBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector2ui size = {};

			limen::stl::string file = ""; // lightmap path under root, %i: the layer
			limen::stl::string root = "";
			limen::stl::string output = "./lightmap.png"; // file under root
			limen::renderer::BakeDesc desc; // samples, bounces, frame, rays; size and layers are set from this behaviour
			size_t dilate = 2; // texels
			limen::renderer::BakeId bake = 0; // from limen::renderer::bake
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
				limen::stl::string mode = "rendered";
				limen::stl::string value = "";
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
			// on a root: `graph.baking.enabled` as set, and active: draws baked into it, unless its model is not bakeable
			bool enabled = true;
			bool active = false;

			enum Changes : uint32_t { BAKE = 1 }; // a root's `enabled`: redraws
			static const limen::property::Table& properties();
			// a root's `graph.baking.*` and `enabled`; size, folder and layers from its model; `graph.baking.resolution` is the importer's
			static const limen::property::Table& ofGraph();
		);
		// derived state, once its description is read
		void LIMEN_API loaded( State& );
	}
}