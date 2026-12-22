#pragma once

#include <uf/config.h>
#include "universal.h"

#if UF_ENV_WINDOWS

namespace spec {
	namespace win32 {
		namespace controller {
			void UF_API initialize();
			void UF_API tick();
			void UF_API terminate();
		}
	}
	namespace controller = win32::controller;
}

#endif