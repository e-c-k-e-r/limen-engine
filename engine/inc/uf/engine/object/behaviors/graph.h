#pragma once

#include <uf/config.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>

namespace uf {
	namespace GraphBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA();
	}
	// a graph node's entity, bound first by uf::graph::make: draw overrides, object, a body sized from its mesh when unset,
	// a delta-placed joint held in place; its graph through its Part
	namespace GraphNodeBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA();
	}
}