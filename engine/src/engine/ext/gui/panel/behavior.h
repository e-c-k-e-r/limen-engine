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
		// a Gui: the panels its metadata's `panel` defines (uf::gui::make), drawn by the immediate Gui while it lives; what a definition's `on` names is called on it (`ent:panel(name)` in Lua)
		UF_BEHAVIOR_DEFINE_METADATA(
			int layer = 0; // over the Guis of a lower one
			bool modal = false; // takes Up, Down, Enter, Escape (and a pad's) while it is shown
			ext::json::Value panel; // its panels' definition: built into them as it starts, then let go (its panels are what it is)

			static const uf::property::Table& properties();
		);
	}
}
