#pragma once

#if !LIMEN_USE_VORBIS
#define LIMEN_USE_ogg 0
#else
#define LIMEN_USE_ogg 1
#include <limen/config.h>
#if LIMEN_USE_TREMOR
	#include <tremor/ivorbisfile.h>
#else
	#include <vorbis/vorbisfile.h>
#endif

#include <limen/utils/audio/audio.h>

namespace ext {
	namespace vorbis {
		void LIMEN_API load( limen::audio::Clip& );
		void LIMEN_API open( limen::audio::Source& );
		void LIMEN_API update( limen::audio::Source& );
		void LIMEN_API close( limen::audio::Clip& );
		void LIMEN_API close( limen::audio::Source& );

		bool LIMEN_API decode( const limen::stl::string& filename, pod::PCM& pcm );
		limen::stl::vector<uint8_t> LIMEN_API encode( const pod::PCM& pcm );
	}
	// alias
	namespace ogg = vorbis;
}
#endif