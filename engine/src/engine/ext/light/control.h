#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace uf { namespace record { class Writer; class Reader; } }

// a switched, patterned light: Source's light styles, Dark's switched lights. its level goes to its lights' light.level and its lightmap layer:
// the pattern's letter now, 'a' dark, 'm' as authored, 'z' 2.5x, a letter per tenth of a second of simulation time; 0 while off
// set up by importers; ticks only while its level changes, asleep until its next letter
namespace ext {
	namespace LightControlBehavior {
		enum class Lights : uint8_t { SELF, CHILDREN };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool on = true;
			uf::stl::string pattern = "m";
			float fade = 0.1f; // seconds per letter of a FadeToPattern
			int32_t layer = -1; // lightmap layer, -1: none
			Lights lights = Lights::SELF; // its entity's lights, or its children's: Dark's `<name>_light`
			bool use = false; // a use toggles it and signals its links on or off
			uf::stl::string sound; // a SoundRef, played on use

			// runtime state, not properties
			struct {
				char letter = 0, to = 0; // a fade's start and end letters, 0: none
				double faded = 0.0; // fade start time
				float lit = -1.0f, layered = -1.0f; // last level sent to its lights and layer, -1: none yet
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// a pattern's level at a time, 'm' is 1
		float levelOf( const uf::stl::string& pattern, double seconds );
		// its level at a time, and when it next changes; < 0: not until an input
		float level( uf::Object&, double seconds, double* next = nullptr );
		// sends its level at a time to its lights and layer
		void advance( uf::Object&, double seconds );
		// on or off by `activator`, with its AmbientSound
		void set( uf::Object&, bool on, size_t activator = 0 );
	}
}
