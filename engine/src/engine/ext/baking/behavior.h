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

			uf::stl::string file = ""; // where its lightmaps are written (%i: a layer's), from its root
			uf::stl::string root = "";
			uf::stl::string output = "./lightmap.png"; // (its file, from its root)
			uf::renderer::BakeDesc desc; // what the renderer is asked for: its samples, bounces, frame and rays (its size and layers its own)
			size_t dilate = 2; // texels its lightmaps are grown out by
			uf::renderer::BakeId bake = 0; // the renderer's (uf::renderer::bake)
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
			// when it starts: the scene's static lights are there (at least one, none came or went for `settle` seconds) and their shadow maps were drawn, `wait` seconds at most
			struct {
				double at = 0; // (2 s after it was created, at the soonest)
				double changed = 0;
				size_t lights = SIZE_MAX;
				float settle = 1.0f;
				float wait = 30.0f;
				bool asked = false;
			} start;
			bool cull = false;
			// a graph's (on its root entity): baked as said (`graph.baking.enabled`), and now (draws drawn into it; unless its model may not be baked)
			bool enabled = true;
			bool active = false;

			void loaded(); // derived state once its values are read (its description's, as it starts)
			enum Changes : uint32_t { BAKE = 1 }; // (a graph's `enabled`: redraws)
			static const uf::property::Table& properties();
			// a graph's `graph.baking.*` and `enabled`; size, folder and layers its model's (`graph.baking.resolution` is its importer's alone)
			static const uf::property::Table& ofGraph();
		);
	}
}