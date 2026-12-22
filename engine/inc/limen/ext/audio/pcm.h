#pragma once
#if !LIMEN_USE_PCM
#define LIMEN_USE_pcm 0
#else
#define LIMEN_USE_pcm 1
#include <limen/config.h>
#include <limen/utils/audio/audio.h>

namespace ext {
	namespace pcm {
		void LIMEN_API load( pod::AudioClip& ); // a .pcm file: nothing to read it by
		void LIMEN_API load( pod::AudioClip&, const pod::PCM& );
		void LIMEN_API open( pod::AudioSource& );
		void LIMEN_API update( pod::AudioSource& );
		void LIMEN_API close( pod::AudioClip& );
		void LIMEN_API close( pod::AudioSource& );

		limen::stl::vector<int16_t> LIMEN_API convertTo16bit( const limen::stl::vector<float>& );
		limen::stl::vector<int16_t> LIMEN_API convertTo16bit( const float*, size_t );
	}
}
#endif