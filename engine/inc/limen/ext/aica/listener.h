#pragma once

#include <limen/config.h>
#if LIMEN_ENV_DREAMCAST

#include "al.h"
#include <limen/utils/math/vector.h>

namespace ext {
	namespace al {
		class LIMEN_API Listener {
		public:
			static void set( ALenum name, ALfloat x, ALfloat y, ALfloat z );
			static void set( ALenum name, const ALfloat* values );
			static pod::Vector3f getPosition();
			static pod::Vector3f getRight();
		};
	}
}
#endif