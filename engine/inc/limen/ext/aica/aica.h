#pragma once

#if LIMEN_ENV_DREAMCAST && LIMEN_USE_AICA
#include <limen/config.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include "al.h"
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