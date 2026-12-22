#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a switched, patterned light: Source's light styles, Dark's switched lights. its level goes to its lights' light.level and its lightmap layer:
// the pattern's letter now, 'a' dark, 'm' as authored, 'z' 2.5x, a letter per tenth of a second of simulation time; 0 while off
// set up by importers; ticks only while its level changes, asleep until its next letter
namespace limen {
	namespace LightControlBehavior {
		enum class Lights : uint8_t { SELF, CHILDREN };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool on = true;
			limen::stl::string pattern = "m";
			float fade = 0.1f; // seconds per letter of a FadeToPattern
			int32_t layer = -1; // lightmap layer, -1: none
			Lights lights = Lights::SELF; // its entity's lights, or its children's: Dark's `<name>_light`
			bool use = false; // a use toggles it and signals its links on or off
			limen::stl::string sound; // a SoundRef, played on use

			// runtime state, not properties
			struct {
				char letter = 0, to = 0; // a fade's start and end letters, 0: none
				double faded = 0.0; // fade start time
				float lit = -1.0f, layered = -1.0f; // last level sent to its lights and layer, -1: none yet
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// a pattern's level at a time, 'm' is 1
		float levelOf( const limen::stl::string& pattern, double seconds );
		// its level at a time, and when it next changes; < 0: not until an input
		float level( limen::Object&, double seconds, double* next = nullptr );
		// sends its level at a time to its lights and layer
		void advance( limen::Object&, double seconds );
		// on or off by `activator`, with its AmbientSound
		void set( limen::Object&, bool on, size_t activator = 0 );
	}
}
