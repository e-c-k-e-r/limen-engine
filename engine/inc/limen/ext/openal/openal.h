#pragma once

#include <limen/config.h>
#if LIMEN_USE_OPENAL && !LIMEN_USE_AICA

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alut.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#define AL_ACTIVE() ( alcGetCurrentContext() != NULL )

#define AL_CHECK_RESULT(f) if ( AL_ACTIVE() ) {\
	(f);\
	ALCenum error = alGetError();\
	if ( error != AL_NO_ERROR ) LIMEN_MSG_ERROR("AL error: {}: {}", ext::al::getError(error), #f);\
}

#define AL_CHECK_RESULT_ENUM( fun, id, e, ... ) if ( AL_ACTIVE() ) {\
	(fun(id, e, __VA_ARGS__));\
	ALCenum error = alGetError();\
	if ( error != AL_NO_ERROR ) LIMEN_MSG_ERROR("AL error: {}: {} ({}, {})", ext::al::getError(error), #fun, id, e);\
}

//	limen::stl::string errorString = alutGetErrorString(alutGetError());
//	if ( errorString != "No ALUT error found" ) LIMEN_MSG_ERROR("AL error: {}", errorString);

#include "source.h"
#include "buffer.h"
#include "filter.h"
#include "listener.h"
#include <limen/utils/audio/metadata.h>
#include <limen/utils/math/transform.h>

namespace ext {
	namespace al {
		void LIMEN_API initialize();
		void LIMEN_API destroy();

		limen::stl::string LIMEN_API getError( ALenum = 0 );
	}
}
#endif