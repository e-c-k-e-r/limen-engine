#pragma once

#include <limen/config.h>
#if LIMEN_USE_OPENAL

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alut.h>

namespace ext {
	namespace al {
		class LIMEN_API Buffer {
		protected:
			limen::stl::vector<ALuint> m_indices;
		public:
		//	Buffer( size_t = 1 );
		//	~Buffer();
			
			bool initialized() const;

			ALuint& getIndex( size_t = 0 );
			ALuint getIndex( size_t = 0 ) const;

			void buffer( ALenum, const ALvoid*, ALsizei, ALsizei, size_t = 0 );
			static void buffer( ALuint index, ALenum, const ALvoid*, ALsizei, ALsizei );

			void set( ALenum, ALint*, size_t = 0 );
			void set( ALenum name, ALint value, size_t i = 0 );
			void get( ALenum name, ALint& value, size_t i = 0 ) const;

			void initialize( size_t = 1 );
			void destroy();
		};
	}
}
#endif