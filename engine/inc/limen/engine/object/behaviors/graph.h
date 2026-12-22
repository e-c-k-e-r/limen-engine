#pragma once

#include <limen/config.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>

namespace limen {
	namespace GraphBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		LIMEN_BEHAVIOR_DEFINE_TRAITS();
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE();
	}
	// a graph node's entity, bound first by limen::graph::make: draw overrides, object, a body sized from its mesh when unset,
	// a delta-placed joint held in place; its graph through its Part
	namespace GraphNodeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		LIMEN_BEHAVIOR_DEFINE_TRAITS();
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE();
	}
}