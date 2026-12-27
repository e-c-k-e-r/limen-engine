#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

#include <cfloat>
#include <cmath>

namespace limen { namespace record { class Writer; class Reader; } }

// the sound of where the player is: of the soundscapes in range that see the listener, the nearest plays, its loops and its sounds at random
// times, until another nearer or the only one there takes over; the last stays while none does, crossfaded over its fade (Source's env_soundscape)
// a sound is heard everywhere (no place: its own AudioEmitterBehavior's), from one of its places (entities by name, where they were as it began: an
// emitter of its own there), or near the listener at random
namespace limen {
	namespace SoundscapeBehavior {
		struct LIMEN_API Loop {
			limen::stl::string sound; // a sound ref
			float volume = 1.0f, pitch = 1.0f;
			int32_t place = -1; // -1: heard everywhere
			float radius = NAN; // metres; nan: the sound's own
			static const limen::property::Table& properties();
		};
		struct LIMEN_API Random {
			limen::stl::vector<limen::stl::string> sounds; // one of them each time
			pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }, time = { 5, 10 }; // picked between, the time until the next in seconds
			int32_t place = -1; // -1: everywhere, -2: near the listener at random
			float radius = NAN;
			static const limen::property::Table& properties();
		};
		// the scene's: which one plays and how far it is from the listener, whether it still may
		struct LIMEN_API Current { size_t uid = 0; float distance = FLT_MAX; bool valid = false; };

		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<Loop> loops;
			limen::stl::vector<Random> randoms;
			limen::stl::vector<limen::stl::string> places; // entities by name, a sound's place its index
			float radius = -1.0f; // metres; -1: any distance
			bool on = true;
			float fade = 3.0f; // seconds a change of soundscape takes
			// runtime: how loud it is (fading to playing or not), what plays, where its places were, when each random sound is next
			struct Playing { size_t on = 0; limen::stl::string file; };
			struct { float gain = 0.0f; double last = -1.0; limen::stl::vector<Playing> playing; limen::stl::vector<pod::Vector3f> points; limen::stl::vector<double> next; bool current = false; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// whether it may play for a listener there and how far it is: on, in its radius and seen from where it is past what does not move
		bool LIMEN_API hears( limen::Object&, const pod::Vector3f& listener, float& distance );
	}
}
