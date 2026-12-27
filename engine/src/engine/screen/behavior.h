#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// what is done to the player's view by I/O: a shake, a fade, a hint (Source's env_shake, env_fade, env_hudhint)
namespace limen {
	// shakes the player's view while it is within `radius` (everywhere: `everywhere`): StartShake, StopShake, Amplitude, Frequency
	namespace ShakeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float amplitude = 0.1f; // metres at most (and a quarter of it, in degrees, rolled)
			float frequency = 2.5f; // new aims a second
			float duration = 1.0f; // seconds
			float radius = 12.7f; // metres from it the player is shaken in
			bool everywhere = false;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// fades the screen to its colour and back (or from it): Fade, FadeReverse
	namespace FadeBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector4f color = { 0, 0, 0, 1 };
			float duration = 2.0f, hold = 0.0f; // seconds to it, held
			bool in = false; // from it to nothing (held first)
			bool stays = false; // kept faded until one fades in

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// shows its hint (%+use%: the key bound to it) for its seconds, or until hidden: ShowHudHint, HideHudHint
	namespace HintBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string text;
			float seconds = 0.0f; // shown this long; 0: until hidden

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
