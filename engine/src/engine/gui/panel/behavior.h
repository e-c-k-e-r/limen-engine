#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen {
	struct Panel : public limen::Object {};

	namespace PanelBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a Gui of the panels its `panel` defines, drawn by the immediate Gui while it lives; a definition's `on` names are called on it, `ent:panel(name)` in Lua
		LIMEN_BEHAVIOR_DEFINE_STATE(
			int layer = 0; // drawn over lower layers
			bool modal = false; // takes Up, Down, Enter, Escape and the pad's while shown
			ext::json::Value panel; // definition, built on start then released: the panels are the truth

			static const limen::property::Table& properties();
		);
	}
}
