#pragma once

#if !LIMEN_USE_MP3
#define LIMEN_USE_mp3 0
#else
#define LIMEN_USE_mp3 1
#include <limen/config.h>
#include <limen/utils/audio/audio.h>

namespace ext {
	// MP3 by dr_mp3 (Source's music: Portal's songs are *#music/*.mp3), as ext::wav: a clip whole or streamed, decoded to 16-bit PCM
	namespace mp3 {
		void LIMEN_API load( limen::audio::Clip& );
		void LIMEN_API open( limen::audio::Source& );
		void LIMEN_API update( limen::audio::Source& );
		void LIMEN_API close( limen::audio::Clip& );
		void LIMEN_API close( limen::audio::Source& );

		bool LIMEN_API decode( const limen::stl::string& filename, pod::PCM& pcm );
	}
}
#endif
