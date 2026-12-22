#pragma once

#include <limen/config.h>
#include "universal.h"

#if LIMEN_ENV_LINUX

namespace spec {
	namespace linux {
		namespace controller {
			void LIMEN_API initialize();
			void LIMEN_API tick();
			void LIMEN_API terminate();
		}
	}
	namespace controller = linux::controller;
}

#endif