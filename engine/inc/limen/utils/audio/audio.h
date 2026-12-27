#pragma once

#include <limen/config.h>

#if LIMEN_USE_OPENAL
#include <limen/ext/openal/openal.h>
#elif LIMEN_ENV_DREAMCAST
#include <limen/ext/aica/aica.h>
#else
	namespace ext {
		namespace al {
			typedef size_t Source;
			typedef size_t Buffer;
		}
	}
	typedef float ALfloat;
#endif

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>

#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/ext/json/json.h>

#include "metadata.h"

namespace limen {
	namespace audio {
		extern LIMEN_API bool muted;
		extern LIMEN_API bool asyncUpdate;
		extern LIMEN_API bool streamsByDefault;
		extern LIMEN_API uint8_t buffers;
		extern LIMEN_API size_t bufferSize;

	#if LIMEN_AUDIO_MAPPED_VOLUMES
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, float> volumes;
	#else
		namespace volumes {
			extern LIMEN_API float bgm;
			extern LIMEN_API float sfx;
			extern LIMEN_API float voice;
		};
	#endif

		void LIMEN_API initialize( limen::audio::Clip& clip, uint8_t buffers = limen::audio::buffers );
		void LIMEN_API initialize( limen::audio::Source& source );
		bool LIMEN_API load( limen::audio::Clip& clip, const limen::stl::string& filename );
		bool LIMEN_API load( limen::audio::Clip& clip, const pod::PCM& pcm );
		void LIMEN_API destroy( limen::audio::Clip& clip );
		void LIMEN_API bind( limen::audio::Source& source, limen::audio::Clip* clip );
		void LIMEN_API play( limen::audio::Source& source );
		void LIMEN_API queue( limen::audio::Source& source, const limen::stl::string& );
		void LIMEN_API pause( limen::audio::Source& source );
		bool LIMEN_API paused( const limen::audio::Source& source );
		void LIMEN_API stop( limen::audio::Source& source );
		void LIMEN_API update( limen::audio::Source& source );
		void LIMEN_API update( limen::audio::Source& source, const pod::Vector3f& position, const pod::Quaternion<>& orientation );
		void LIMEN_API destroy( limen::audio::Source& source );
		void LIMEN_API destroy( limen::audio::Clip& clip );
		bool LIMEN_API decode( const limen::stl::string& filename, pod::PCM& pcm );
		limen::stl::vector<uint8_t> LIMEN_API encode( const limen::stl::string& extension, pod::PCM& pcm );
		void LIMEN_API listener( const pod::Transform<>& transform );
		void LIMEN_API loop( limen::audio::Source& source, bool state );
		void LIMEN_API position( limen::audio::Source& source, const pod::Vector3f& v );
		void LIMEN_API orientation( limen::audio::Source& source, const pod::Quaternion<>& q );
		float LIMEN_API time( limen::audio::Source& source ); // non-const because apparently it needs to mutate the timer?
		float LIMEN_API time( const limen::audio::Source& source );
		void LIMEN_API time( limen::audio::Source& source, float v );
		float LIMEN_API pitch( const limen::audio::Source& source );
		void LIMEN_API pitch( limen::audio::Source& source, float v );
		float LIMEN_API gain( const limen::audio::Source& source );
		void LIMEN_API gain( limen::audio::Source& source, float v );
		// a mix's volume (1: none such); a source's gain as its share of a mix ("": its share is its gain), kept for when the mix's volume changes
		float LIMEN_API volumeOf( const limen::stl::string& mix );
		void LIMEN_API level( limen::audio::Source& source, const limen::stl::string& mix, float share );
		float LIMEN_API rolloff( const limen::audio::Source& source );
		void LIMEN_API rolloff( limen::audio::Source& source, float v );
		float LIMEN_API maxDistance( const limen::audio::Source& source );
		void LIMEN_API maxDistance( limen::audio::Source& source, float v );
		float LIMEN_API referenceDistance( const limen::audio::Source& source );
		void LIMEN_API referenceDistance( limen::audio::Source& source, float v );
		void LIMEN_API spatial( limen::audio::Source& source, bool s );


		float LIMEN_API distance( const pod::Vector3f& position );
		float LIMEN_API occlusion( const pod::Vector3f& position );
		void LIMEN_API occlude( limen::audio::Source& source, float factor );
		void LIMEN_API acoustics( const pod::Vector3f&, const pod::Quaternion<>&, float&, float&, int& );
	}
}

#include "emitter.h"