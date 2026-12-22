#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a line of text for the player: Source's game_text, env_message, Dark's TrapMessage
// no HUD line yet: showing fires OnShowMessage with its text and nothing draws it
namespace limen {
	namespace TextMessageBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string text;
			float time = 5.0f; // seconds shown
			pod::Vector3f colour = { 1, 1, 1 };
			bool use = false; // a use shows it

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// fires OnShowMessage with its text and activator
		void show( limen::Object&, size_t activator = 0 );
	}
}
