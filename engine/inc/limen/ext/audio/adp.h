#pragma once

#if !LIMEN_USE_ADP
#define LIMEN_USE_adp 0
#else
#define LIMEN_USE_adp 1
#include <limen/config.h>

#include <limen/utils/audio/audio.h>

namespace ext {
	namespace adp {
		void LIMEN_API load( pod::AudioClip& );
		void LIMEN_API open( pod::AudioSource& );
		void LIMEN_API update( pod::AudioSource& );
		void LIMEN_API close( pod::AudioClip& );
		void LIMEN_API close( pod::AudioSource& );

		bool LIMEN_API decode( const limen::stl::string& filename, pod::PCM& pcm );
		limen::stl::vector<uint8_t> LIMEN_API encode( const pod::PCM& pcm );
	}
}
#endif