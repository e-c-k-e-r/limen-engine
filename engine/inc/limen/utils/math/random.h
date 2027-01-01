#pragma once

#include <limen/config.h>
#include <cstddef>
#include <cstdint>

// the game's random numbers, from streams a seed sets (a demo seeds them as it records and as it plays, so its play draws what its recording drew)
namespace limen {
	namespace random {
		struct LIMEN_API Stream {
			uint64_t state = 0x9E3779B97F4A7C15ull;
			uint32_t next(); // (any thread: a stream draws under a lock)
			float unit(); // [0, 1)
			float between( float lo, float hi ); // [lo, hi)
			size_t below( size_t count ); // [0, count), 0 for none
			void seed( uint64_t );
		};
		// what plays out: weapons, NPCs, logic, spawns
		extern LIMEN_API Stream world;
		// what is heard: a sound's wave and pitch, a soundscape's, the music's; drawn on its own so what plays out draws the same whatever is heard
		extern LIMEN_API Stream sound;

		inline uint32_t next() { return world.next(); }
		inline float unit() { return world.unit(); }
		inline float between( float lo, float hi ) { return world.between( lo, hi ); }
		inline size_t below( size_t count ) { return world.below( count ); }
		// every stream from one seed
		void LIMEN_API seed( uint64_t );
	}
}
