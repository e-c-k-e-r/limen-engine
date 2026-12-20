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
	// a graph node's entity, set up before the rest of it starts (uf::graph::make binds it first): its draw overrides, its object, its body's size
	// where it says none (its mesh's), a joint a delta placed held there; its graph through its Part
	namespace GraphNodeBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA();
	}
}