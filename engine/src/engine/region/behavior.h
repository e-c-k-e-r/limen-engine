#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/region/region.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace RegionBehavior {
		// property change effects
		enum Changes : uint32_t { GRID = 1 }; // chunks rebuilt on the new grid
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// grid of chunks around the controller, created within `range`, released past `keep` times as far
		LIMEN_BEHAVIOR_DEFINE_STATE(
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
			limen::region::Map map; // cells reached so far
			limen::region::Streamer streamer;
			limen::stl::unordered_map<limen::region::Id, size_t> chunks;

			static const limen::property::Table& properties();
		);
	}
}