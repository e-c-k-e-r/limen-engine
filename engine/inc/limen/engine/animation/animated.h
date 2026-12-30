#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// an entity whose model plays its clips and shows its variants by I/O (Source's prop_dynamic): a clip once then its default looping (none: held at
// its end), its default, how fast; a skin, one of the meshes its graph has for it. OnAnimationBegun as one starts, OnAnimationDone as it ends; a clip
// played once plays its sounds as it comes to them (Source's AE_CL_PLAYSOUND and AE_CL_STOPSOUND: an elevator's doors)
// none ticks: an end or a sound is an input sent to itself on the I/O clock, tagged with a generation so a stale one is dropped
namespace limen {
	namespace AnimatedBehavior {
		// a sound of a clip: played (or stopped) this far into it
		struct LIMEN_API Sound {
			limen::stl::string clip, sound;
			float seconds = 0.0f;
			bool stop = false;
			static const limen::property::Table& properties();
		};
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string animation; // its default clip, looping; none: what a clip ends at it holds
			float rate = 1.0f; // how fast its clips play
			// its skins: meshes of its graph's model, by key or the end of one (a Source model's variant: `<model>#body0skin2`), by skin; none: none
			limen::stl::vector<limen::stl::string> skins;
			int32_t skin = 0;
			limen::stl::vector<Sound> sounds; // its clips'

			// runtime state, not properties
			struct {
				limen::stl::string clip; // the one played once, until it ends
				limen::stl::string last; // the one played once that it shows: playing, or held at its end with no default after it
				float from = -1.0f; // a record's: seconds into `last` it plays again from as its model comes in (below 0: none to)
				uint32_t generation = 0; // of its ends: one of a clip since replaced is dropped
				int32_t shown = -1; // the skin it draws
				limen::stl::unordered_map<limen::stl::string, limen::stl::string> playing; // a sound's file, by its sound: what stopping it stops
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// a clip once, then its default; false: it has no such clip
		bool LIMEN_API play( limen::Object&, const limen::stl::string& clip );
		// its default clip, played now unless one plays once
		void LIMEN_API setDefault( limen::Object&, const limen::stl::string& clip );
		// drawn with its skin; false: none such
		bool LIMEN_API setSkin( limen::Object&, int32_t skin );
	}
}
