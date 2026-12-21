#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/region/region.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace RegionBehavior {
		// property change effects
		enum Changes : uint32_t { GRID = 1 }; // chunks rebuilt on the new grid
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// grid of chunks around the controller, created within `range`, released past `keep` times as far
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				pod::Vector3ui chunkRange = { 3, 1, 3 };
				pod::Vector3ui chunkSize = { 32, 32, 32 };

				float cooldown = 5.0f;
				float keep = 1.25f;
				uint32_t budget = 0;
			} settings;

			struct {
				float checkTime = 0.0f;
				pod::Vector3i controllerCell = {};
				bool pending = false; // the last look ran out of budget
			} last;

			bool ready = false;
			uf::region::Map map; // cells reached so far
			uf::region::Streamer streamer;
			uf::stl::unordered_map<uf::region::Id, size_t> chunks;

			static const uf::property::Table& properties();
		);
	}
}