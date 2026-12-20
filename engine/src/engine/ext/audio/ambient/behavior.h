#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>

namespace uf { namespace record { class Writer; class Reader; } }

// a sound of a place, played by its entity's emitter as it is told (Source's ambient_generic; Dark's ambients and sound traps): its SoundRef, looped (or per its
// file or schema), where it is or everywhere. One that loops is on or off, and what plays is played again from its record; one that does not is played
// once each time it is told to. It does not tick: a fade is a step it sends itself each tenth of a second
namespace ext {
	namespace AmbientSoundBehavior {
		enum class Loop : uint8_t { AUTO, YES, NO };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string sound; // a SoundRef: a file, script:, schema:, tags:
			bool on = true; // sounding from the start
			Loop loop = Loop::AUTO; // auto: per its file (a wave's loop points) or its schema
			bool spatial = true; // heard from where it is (else everywhere)
			float volume = 1.0f;
			float radius = 0.0f; // how far it is heard, metres (0: as it resolves, else its emitter's)
			float pitch = 1.0f;
			pod::Vector2f fade = { 0, 0 }; // seconds it fades in as it starts, out as it stops
			float volumeUnits = 1.0f, pitchUnits = 1.0f; // a unit of what Volume and Pitch say (Source's: a tenth, a hundredth)

			// what it is doing (not properties)
			struct {
				bool on = false; // sounding, or to sound as its scene starts (one that loops)
				bool restored = false; // (from its record)
				float volume = 1.0f, pitch = 1.0f; // as Volume and Pitch set them
				uf::stl::string file; // what plays
				float gain = 1.0f; // a fade's share of its volume
				float from = 1.0f, to = 1.0f; // a fade's
				double faded = 0.0; float fading = 0.0f; // when it began, over how long (0: none)
				uint32_t generation = 0; // (of its fades: a step of another is dropped)
				struct { bool on = true; float volume = 1.0f, pitch = 1.0f; } began;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// it plays (one that does not loop: once more), or stops
		void play( uf::Object& );
		void stop( uf::Object& );
		// on or off as something it goes with is (a LightControl's hum): what loops starts or stops, what does not is left
		void set( uf::Object&, bool on );
		// whether it loops: its own setting, else what it resolves to
		bool loops( uf::Object& );
	}
}
