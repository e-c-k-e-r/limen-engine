#pragma once
#if !LIMEN_USE_PCM
#define LIMEN_USE_pcm 0
#else
#define LIMEN_USE_pcm 1
#include <limen/config.h>
#include <limen/utils/audio/audio.h>

namespace ext {
	namespace pcm {
		void LIMEN_API load( limen::audio::Clip& ); // a .pcm file: nothing to read it by
		void LIMEN_API load( limen::audio::Clip&, const pod::PCM& );
		void LIMEN_API open( limen::audio::Source& );
		void LIMEN_API update( limen::audio::Source& );
		void LIMEN_API close( limen::audio::Clip& );
		void LIMEN_API close( limen::audio::Source& );

		limen::stl::vector<int16_t> LIMEN_API convertTo16bit( const limen::stl::vector<float>& );
		limen::stl::vector<int16_t> LIMEN_API convertTo16bit( const float*, size_t );
	}
}
#endif