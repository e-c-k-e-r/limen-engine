#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// what is heard about a place is heard again from somewhere else: sounds played within `range` of what it listens at (its target, else itself),
// played again at its speaker, `gain` times as loud (Source's env_microphone: Breen's broadcast from his hidden room to the station's screens)
namespace limen {
	namespace MicrophoneBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string target; // where it listens, by name; none: where it is
			limen::stl::string speaker; // where it is heard again, by name; none: nowhere
			float range = 9.0f; // m
			float gain = 1.0f;
			bool on = true;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
