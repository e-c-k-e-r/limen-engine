#pragma once

#include <limen/config.h>
#include "universal.h"

#if LIMEN_ENV_WINDOWS

namespace spec {
	namespace win32 {
		namespace controller {
			void LIMEN_API initialize();
			void LIMEN_API tick();
			void LIMEN_API terminate();
		}
	}
	namespace controller = win32::controller;
}

#endif