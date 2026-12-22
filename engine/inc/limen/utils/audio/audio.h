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
#include <limen/utils/serialize/serializer.h>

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

		void LIMEN_API initialize( pod::AudioClip& clip, uint8_t buffers = limen::audio::buffers );
		void LIMEN_API initialize( pod::AudioSource& source );
		bool LIMEN_API load( pod::AudioClip& clip, const limen::stl::string& filename );
		bool LIMEN_API load( pod::AudioClip& clip, const pod::PCM& pcm );
		void LIMEN_API destroy( pod::AudioClip& clip );
		void LIMEN_API bind( pod::AudioSource& source, pod::AudioClip* clip );
		void LIMEN_API play( pod::AudioSource& source );
		void LIMEN_API queue( pod::AudioSource& source, const limen::stl::string& );
		void LIMEN_API pause( pod::AudioSource& source );
		bool LIMEN_API paused( const pod::AudioSource& source );
		void LIMEN_API stop( pod::AudioSource& source );
		void LIMEN_API update( pod::AudioSource& source );
		void LIMEN_API update( pod::AudioSource& source, const pod::Vector3f& position, const pod::Quaternion<>& orientation );
		void LIMEN_API destroy( pod::AudioSource& source );
		void LIMEN_API destroy( pod::AudioClip& clip );
		bool LIMEN_API decode( const limen::stl::string& filename, pod::PCM& pcm );
		limen::stl::vector<uint8_t> LIMEN_API encode( const limen::stl::string& extension, pod::PCM& pcm );
		void LIMEN_API listener( const pod::Transform<>& transform );
		void LIMEN_API loop( pod::AudioSource& source, bool state );
		void LIMEN_API position( pod::AudioSource& source, const pod::Vector3f& v );
		void LIMEN_API orientation( pod::AudioSource& source, const pod::Quaternion<>& q );
		float LIMEN_API time( pod::AudioSource& source ); // non-const because apparently it needs to mutate the timer?
		float LIMEN_API time( const pod::AudioSource& source );
		void LIMEN_API time( pod::AudioSource& source, float v );
		float LIMEN_API pitch( const pod::AudioSource& source );
		void LIMEN_API pitch( pod::AudioSource& source, float v );
		float LIMEN_API gain( const pod::AudioSource& source );
		void LIMEN_API gain( pod::AudioSource& source, float v );
		float LIMEN_API rolloff( const pod::AudioSource& source );
		void LIMEN_API rolloff( pod::AudioSource& source, float v );
		float LIMEN_API maxDistance( const pod::AudioSource& source );
		void LIMEN_API maxDistance( pod::AudioSource& source, float v );
		float LIMEN_API referenceDistance( const pod::AudioSource& source );
		void LIMEN_API referenceDistance( pod::AudioSource& source, float v );
		void LIMEN_API spatial( pod::AudioSource& source, bool s );


		float LIMEN_API distance( const pod::Vector3f& position );
		float LIMEN_API occlusion( const pod::Vector3f& position );
		void LIMEN_API occlude( pod::AudioSource& source, float factor );
		void LIMEN_API acoustics( const pod::Vector3f&, const pod::Quaternion<>&, float&, float&, int& );
	}
}

#include "emitter.h"