#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>

namespace uf { namespace record { class Writer; class Reader; } }

// a line of text for the player: Source's game_text, env_message, Dark's TrapMessage
// no HUD line yet: showing fires OnShowMessage with its text and nothing draws it
namespace ext {
	namespace TextMessageBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string text;
			float time = 5.0f; // seconds shown
			pod::Vector3f colour = { 1, 1, 1 };
			bool use = false; // a use shows it

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// fires OnShowMessage with its text and activator
		void show( uf::Object&, size_t activator = 0 );
	}
}
