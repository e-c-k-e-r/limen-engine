#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace uf { namespace record { class Writer; class Reader; } }

// a light that is switched and runs a pattern (Source's light entities, their styles and patterns; Dark's switched lights): the level it is lit at goes to its
// lights (light.level: their power stays the authored one) and to its lightmap layer, its pattern's letter now ('a' dark, 'm' as it is, 'z' twice and a half
// that, a letter a tenth of a second on the simulation's clock), none while it is off. Its importer sets it up; it ticks only while its level changes (a
// pattern of more than one letter, a fade), asleep until its next letter
namespace ext {
	namespace LightControlBehavior {
		enum class Lights : uint8_t { SELF, CHILDREN };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool on = true;
			uf::stl::string pattern = "m";
			float fade = 0.1f; // seconds a letter, as FadeToPattern goes from its pattern's first letter to the new one's
			int32_t layer = -1; // the lightmap layer it lights (none: -1)
			Lights lights = Lights::SELF; // the lights it drives: its entity's, or its children's (Dark's `<name>_light`)
			bool use = false; // a use toggles it, and signals the way it went
			uf::stl::string sound; // a SoundRef, played as it is used

			// what it is doing (not properties)
			struct {
				char letter = 0, to = 0; // a fade's letter as it began, and the one it goes to (0: none)
				double faded = 0.0; // when the fade began
				float lit = -1.0f, layered = -1.0f; // what it put to its lights and to its layer (-1: nothing yet)
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// a pattern's level at a time: its letter of that tenth of a second ('m' 1)
		float levelOf( const uf::stl::string& pattern, double seconds );
		// its level at a time, and when that next changes (less than 0: not until it gets an input)
		float level( uf::Object&, double seconds, double* next = nullptr );
		// its level at a time put to its lights and its layer
		void advance( uf::Object&, double seconds );
		// on or off, by `activator`: an AmbientSound of it with it
		void set( uf::Object&, bool on, size_t activator = 0 );
	}
}
