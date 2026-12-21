#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace ext {
	struct Panel : public uf::Object {};

	namespace PanelBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a Gui of the panels its `panel` defines, drawn by the immediate Gui while it lives; a definition's `on` names are called on it, `ent:panel(name)` in Lua
		UF_BEHAVIOR_DEFINE_METADATA(
			int layer = 0; // drawn over lower layers
			bool modal = false; // takes Up, Down, Enter, Escape and the pad's while shown
			ext::json::Value panel; // definition, built on start then released: the panels are the truth

			static const uf::property::Table& properties();
		);
	}
}
