#pragma once

#include <limen/config.h>
#if LIMEN_ENV_DREAMCAST

#include "al.h"

namespace ext {
	namespace al {
		class LIMEN_API Source {
		protected:
			ALuint m_index = 0;
		public:
			void initialize();
			void destroy();

			ALuint& getIndex();
			ALuint getIndex() const;

			void get( ALenum name, ALfloat& x ) const;
			void get( ALenum name, ALfloat& x, ALfloat& y, ALfloat& z ) const;
			void get( ALenum name, ALfloat* f ) const;

			void get( ALenum name, ALint& x ) const;
			void get( ALenum name, ALint& x, ALint& y, ALint& z ) const;
			void get( ALenum name, ALint* f ) const;
			
			void set( ALenum name, ALfloat x );
			void set( ALenum name, ALfloat x, ALfloat y, ALfloat z );
			void set( ALenum name, const ALfloat* f );

			void set( ALenum name, ALint x );
			void set( ALenum name, ALint x, ALint y, ALint z );
			void set( ALenum name, const ALint* f );

			void get( const limen::stl::string& name, ALfloat& x ) const;
			void get( const limen::stl::string& name, ALfloat& x, ALfloat& y, ALfloat& z ) const;
			void get( const limen::stl::string& name, ALfloat* f ) const;

			void get( const limen::stl::string& name, ALint& x ) const;
			void get( const limen::stl::string& name, ALint& x, ALint& y, ALint& z ) const;
			void get( const limen::stl::string& name, ALint* f ) const;

			void set( const limen::stl::string& name, ALfloat x );
			void set( const limen::stl::string& name, ALfloat x, ALfloat y, ALfloat z );
			void set( const limen::stl::string& name, const ALfloat* f );

			void set( const limen::stl::string& name, ALint x );
			void set( const limen::stl::string& name, ALint x, ALint y, ALint z );
			void set( const limen::stl::string& name, const ALint* f );

			void queue( ALsizei n, ALuint* buffers );
			void unqueue( ALsizei n, ALuint* buffers );

			void play();
			void pause();
			void stop();
			bool playing() const;
			// the AICA channel a playing sound effect is on (a stereo one's right the next), -1 none (a stream's are KallistiOS's own)
			int channel() const;
		};
	}
}
#endif