#pragma once

#include <limen/config.h>
#if LIMEN_USE_OPENAL


#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alut.h>

namespace ext {
	namespace al {
		class LIMEN_API Listener {
		public:
			static void set( ALenum name, ALfloat x, ALfloat y, ALfloat z );
			static void set( ALenum name, const ALfloat* values );
		};
	}
}
#endif