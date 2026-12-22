#pragma once

#include <uf/config.h>
#include "universal.h"

#if UF_ENV_LINUX

namespace spec {
	namespace linux {
		namespace controller {
			void UF_API initialize();
			void UF_API tick();
			void UF_API terminate();
		}
	}
	namespace controller = linux::controller;
}

#endif