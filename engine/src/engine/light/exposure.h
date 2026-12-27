#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// what drives its scene's exposure by I/O (the scene's light.adaptation and bloom): the least and most it adapts to, how fast, an exposure held or
// blended to and let go, the bloom's strength (Source's env_tonemap_controller). Ticks only while it blends
namespace limen {
	namespace ExposureControlBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			// runtime state, not properties: a blend of the held exposure (from, to, over start to end), the scene's own range and rate (kept: taken)
			struct { float from = 1.0f, to = 1.0f; double start = 0.0, end = -1.0; bool kept = false; float min = 0.5f, max = 2.0f, rate = 1.0f; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// the held exposure blended to `to` over `seconds` from what is held now (else 1), then let go (adapted from there)
		void blend( limen::Object&, float to, float seconds );
	}
}
