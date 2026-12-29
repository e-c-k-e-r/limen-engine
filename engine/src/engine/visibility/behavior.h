#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// it comes into sight and goes from it, fading: seen as opaque as `alpha` (its draws' colour's alpha, over its materials'), not drawn at all at none;
// FadeIn and FadeOut take it there at `rate` a second (their number: over so many seconds instead). It says `sound` as it fades in and loops `loop`
// until it fades out (System Shock 2's apparitions, its TransluceInOut objects). None ticks: its steps are inputs sent to itself on the I/O clock
namespace limen {
	namespace VisibilityBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float alpha = 1.0f; // how opaque it is seen
			float rate = 1.0f; // how much of its alpha a second it fades by
			bool shown = true; // seen from its start
			limen::stl::string sound; // said as it fades in
			limen::stl::string loop; // looped from its fading in to its fading out

			// runtime state, not properties
			struct {
				float at = -1.0f, to = 0.0f; // its alpha now, and where it fades to (-1: not yet set)
				float speed = 0.0f; // alpha a second this fade goes by
				double last = -1.0; // I/O clock at its last step
				uint32_t generation = 0; // of its steps: one sent before another fade is dropped
				limen::stl::string looping; // the file it loops
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// it fades in (to its alpha) or out (to none), over `seconds` (0: at its rate)
		void fade( limen::Object&, bool in, float seconds = 0.0f );
		// its alpha now, 0 unseen
		float alphaOf( limen::Object& );
	}
}
