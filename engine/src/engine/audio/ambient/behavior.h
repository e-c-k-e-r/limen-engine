#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a sound of a place played by its entity's emitter on input: Source's ambient_generic, Dark's ambients and sound traps
// a looping one is on or off and resumes from its record; a one-shot plays once per input
// no tick: a fade is a step it sends itself each tenth of a second
namespace limen {
	namespace AmbientSoundBehavior {
		enum class Loop : uint8_t { AUTO, YES, NO };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string sound; // a SoundRef: a file, script:, schema:, tags:
			bool on = true; // sounding from the start
			Loop loop = Loop::AUTO; // auto: a wave's loop points, or its schema
			bool spatial = true; // false: heard everywhere
			float volume = 1.0f;
			float radius = 0.0f; // metres, 0: as resolved, else the emitter's
			float reference = 0.0f; // metres heard whole, 0: as resolved, else the emitter's
			float pitch = 1.0f;
			pod::Vector2f fade = { 0, 0 }; // seconds in on start, out on stop
			float volumeUnits = 1.0f, pitchUnits = 1.0f; // scale of Volume and Pitch inputs, Source's: 1/10, 1/100
			limen::stl::string from; // the entity it sounds from, by its I/O name (Source's SourceEntityName: a radio's, an elevator's): played on it, going where it goes; none: itself

			// runtime state, not properties
			struct {
				bool on = false; // sounding, or a loop to start with its scene
				bool restored = false; // from its record
				float volume = 1.0f, pitch = 1.0f; // as set by Volume and Pitch
				limen::stl::string file; // what plays
				size_t voice = 0; // the entity it plays on (0: itself)
				float gain = 1.0f; // fade multiplier on volume
				float from = 1.0f, to = 1.0f; // fade gains
				double faded = 0.0; float fading = 0.0f; // fade start, duration; 0: none
				uint32_t generation = 0; // fade id: steps of a stale fade are dropped
				struct { bool on = true; float volume = 1.0f, pitch = 1.0f; } began;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// a one-shot plays once more
		void play( limen::Object& );
		void stop( limen::Object& );
		// follows something it goes with, a LightControl's hum: loops start or stop, one-shots are left
		void set( limen::Object&, bool on );
		// its own setting, else what its sound resolves to
		bool loops( limen::Object& );
	}
}
